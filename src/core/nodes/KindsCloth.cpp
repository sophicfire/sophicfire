// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63B (docs/commands/batch63_pattern_cloth.md, "63B 布料求解"): the cloth.* nodes. They hand on the same goals the
// ClothSim command solves (core/Cloth.h), so a Solver or Live Solver node drapes the cloth as the command does:
// - Cloth Pattern: the model's pattern pieces and seams (Pattern, Seam) meshed and made into goals (stretch, bending,
//   seams ramped in, each piece's force, pins, rigid pieces, the floor, the model's solids to collide with), and the
//   pieces' meshes where they are placed (the Solver gives them back draped).
// - Cloth Mesh: a closed planar curve meshed the Balloon way (an outline about a cell apart, a lattice inside).
// - Cloth Goals: a mesh's stretch and bending goals and a force (WEINKLE's stiffness, shrink and force).
// - Cloth Collide: points kept off a solid (a sphere, box or cylinder by its formula, any other mesh, SubD, polysurface
//   or SDF by the distance to it).
// Added with addKindSource.
#include <algorithm>
#include <cmath>
#include <set>

#include "core/Cloth.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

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

std::vector<NodeKind> clothKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("cloth.pattern", "Cloth Pattern", "Physics");
        k.inputs = {whole("Density", Type::Number, num(0)), whole("Collide", Type::Boolean, boolean(true)), whole("Floor", Type::Boolean, boolean(true)),
                    whole("Floor Height", Type::Number, num(0))};
        k.outputs = {out("Goals", Type::Geometry), out("Meshes", Type::Geometry), out("Particles", Type::Integer)};
        k.readsModel = true;
        k.mainThread = true;
        k.run = [](RunArgs& a, std::string& error) {
            if (!a.ctx.model) {
                error = tr("Cloth Pattern needs the model (its pattern pieces).");
                return false;
            }
            ClothRunOptions o;
            o.params = clothParams(*a.ctx.model);
            const double density = number(a.in[0]);
            if (density > 0) o.params.meshDensity = std::clamp(density, 10.0, 42.0);
            o.collideAll = yes(a.in[1]);
            o.floor = yes(a.in[2]);
            o.floorZ = number(a.in[3]);
            ClothSim sim;
            std::string why;
            if (!sim.setup(*a.ctx.model, o, &why)) {
                error = why;
                return false;
            }
            for (const std::string& p : sim.meshing().problems) a.warnings.push_back(p);
            for (const ph::GoalPtr& g : sim.solver().goals()) a.out[0].push_back(goalValue(g));
            for (const ClothPieceMesh& pm : sim.meshing().pieces) a.out[1].push_back(geometry(new ON_Mesh(pm.mesh(pm.placed))));
            a.out[2].push_back(Value::integer(static_cast<long long>(sim.solver().positions().size())));
            return true;
        };
        addKindDescription("cloth.pattern", QT_TRANSLATE_NOOP("DNURBS", "The model's pattern pieces and seams as cloth goals for a Solver or Live Solver, the same goals ClothSim solves: stretch, bending, the seams ramped in, each piece's force and pins, rigid pieces, the floor and the model's solids; Meshes are the pieces where they are placed"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("cloth.mesh", "Cloth Mesh", "Physics");
        k.inputs = {in("Curve", Type::Geometry), in("Cell Size", Type::Number, num(0))};
        k.outputs = {out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            ON_Plane pl;
            if (!c || !c->IsClosed() || !c->IsPlanar(&pl, std::max(tolerance(a.ctx), 1e-6))) {
                error = tr("Curve takes a closed planar curve.");
                return false;
            }
            const ON_Interval d = c->Domain();
            std::vector<ON_3dPoint> outline;
            for (int i = 0; i < 512; ++i) outline.push_back(c->PointAt(d.ParameterAt(i / 512.0)));
            double cell = number(a.in[1]);
            if (!(cell > 0)) {
                const ON_BoundingBox b = c->BoundingBox();
                cell = b.Diagonal().Length() / 30;
            }
            std::vector<ON_3dPoint> pts;
            std::vector<std::array<int, 3>> tris;
            std::string why;
            if (!meshOutline(outline, pl, cell, pts, tris, &why)) {
                error = why;
                return false;
            }
            auto* m = new ON_Mesh(int(tris.size()), int(pts.size()), true, false);
            for (const ON_3dPoint& p : pts) m->m_V.Append(ON_3fPoint(p));
            for (const auto& t : tris) m->SetTriangle(m->m_F.Count(), t[0], t[1], t[2]);
            m->ComputeFaceNormals();
            m->ComputeVertexNormals();
            a.out[0].push_back(geometry(m));
            return true;
        };
        addKindDescription("cloth.mesh", QT_TRANSLATE_NOOP("DNURBS", "A closed planar curve meshed as cloth is, the Balloon way: its outline about a Cell Size apart, a triangular lattice inside (Cell Size 0: about 30 across)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("cloth.goals", "Cloth Goals", "Physics");
        k.inputs = {in("Mesh", Type::Geometry), in("Stiffness", Type::Number, num(0.64)), in("Shrink", Type::Number, num(1)), in("Force", Type::Number, num(0))};
        k.outputs = {out("Goals", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            auto g = sharedOf(a.in[0]);
            auto mesh = g ? std::dynamic_pointer_cast<const ON_Mesh>(g) : nullptr;
            if (!mesh || mesh->m_F.Count() == 0) {
                error = tr("Mesh takes a mesh.");
                return false;
            }
            std::vector<ON_3dPoint> pts;
            for (int i = 0; i < mesh->m_V.Count(); ++i) pts.push_back(mesh->Vertex(i));
            std::vector<std::array<int, 3>> tris;
            for (int f = 0; f < mesh->m_F.Count(); ++f) {
                const ON_MeshFace& face = mesh->m_F[f];
                tris.push_back({face.vi[0], face.vi[1], face.vi[2]});
                if (face.IsQuad()) tris.push_back({face.vi[0], face.vi[2], face.vi[3]});
            }
            std::vector<std::pair<int, int>> edges;
            std::vector<double> rest;
            std::set<std::pair<int, int>> seen;
            for (const auto& t : tris)
                for (int k2 = 0; k2 < 3; ++k2) {
                    const int u = std::min(t[size_t(k2)], t[size_t((k2 + 1) % 3)]), v = std::max(t[size_t(k2)], t[size_t((k2 + 1) % 3)]);
                    if (u == v || !seen.insert({u, v}).second) continue;
                    edges.push_back({u, v});
                    rest.push_back(pts[size_t(u)].DistanceTo(pts[size_t(v)]));
                }
            const double stiff = std::clamp(number(a.in[1]), 0.2, 1.0);
            auto scale = std::make_shared<ClothScale>();
            scale->now = std::clamp(number(a.in[2]), 0.6, 1.4);
            scale->target = scale->now;
            auto s = std::const_pointer_cast<ph::Goal>(cloth::stretch(pts, edges, rest, scale, cloth::stretchStrength(stiff)));
            if (!s) {
                error = tr("Mesh takes a mesh.");
                return false;
            }
            s->source = mesh;  // the Solver gives the mesh back moved
            a.out[0].push_back(goalValue(s));
            if (auto b = cloth::bend(pts, tris, cloth::bendStrength(stiff), scale)) a.out[0].push_back(goalValue(b));
            const double force = std::clamp(number(a.in[3]), -800.0, 800.0);
            if (force != 0) {
                double mean = 0;
                for (double r : rest) mean += r;
                mean /= std::max<size_t>(rest.size(), 1);
                a.out[0].push_back(goalValue(ph::load(pts, cloth::loadOf(force, mean), 0.05)));
            }
            return true;
        };
        addKindDescription("cloth.goals", QT_TRANSLATE_NOOP("DNURBS", "A cloth mesh's goals as ClothSim makes them: every edge kept at its length times Shrink (0.6-1.4), a hinge on every inner edge (both by Stiffness, 0.2-1, WEINKLE's), and Force up (+) or down (-), -800 to 800"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("cloth.collide", "Cloth Collide", "Physics");
        k.inputs = {in("Points", Type::Geometry), in("Solid", Type::Geometry), in("Gap", Type::Number, num(0))};
        k.outputs = {out("Goal", Type::Geometry), out("Body", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            for (const Value& v : a.in[0]) {
                if (const ON_3dPoint* p = v.asPoint()) pts.push_back(*p);
                else if (const ON_Geometry* g = geometryOf(v)) {
                    const auto ps = ph::pointsOf(*g);
                    pts.insert(pts.end(), ps.begin(), ps.end());
                }
            }
            if (pts.empty()) {
                error = tr("Points takes points or a mesh (its vertices).");
                return false;
            }
            ON_BoundingBox b;
            for (const ON_3dPoint& p : pts) b.Set(p, b.IsValid());
            std::string kindName;
            auto body = clothBodyOf(sharedOf(a.in[1]), tolerance(a.ctx), std::max(b.Diagonal().Length() / 20, 1e-6), &kindName);
            if (!body) {
                error = tr("Solid takes a solid: a mesh, SubD, surface, polysurface or SDF.");
                return false;
            }
            a.out[0].push_back(goalValue(ph::collideBody(pts, body, std::max(number(a.in[2]), 0.0), 1, true)));
            a.out[1].push_back(Value::text(kindName));
            return true;
        };
        addKindDescription("cloth.collide", QT_TRANSLATE_NOOP("DNURBS", "Points kept off a solid, Gap from its surface, at once (a hard goal): a sphere, box or cylinder by its formula, any other mesh, SubD, surface, polysurface or SDF by the distance to it. Body says which"));
        ks.push_back(std::move(k));
    }
    return ks;
}

const bool added = addKindSource([] { return clothKinds(); });

}  // namespace

// The words the cloth nodes' names and ports use (for tools/i18n; the editor translates each).
const std::vector<std::string>& clothNodeWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Cloth Pattern"), QT_TRANSLATE_NOOP("DNURBS", "Cloth Mesh"),   QT_TRANSLATE_NOOP("DNURBS", "Cloth Goals"),
        QT_TRANSLATE_NOOP("DNURBS", "Cloth Collide"), QT_TRANSLATE_NOOP("DNURBS", "Density"),      QT_TRANSLATE_NOOP("DNURBS", "Collide"),
        QT_TRANSLATE_NOOP("DNURBS", "Floor"),         QT_TRANSLATE_NOOP("DNURBS", "Floor Height"), QT_TRANSLATE_NOOP("DNURBS", "Meshes"),
        QT_TRANSLATE_NOOP("DNURBS", "Particles"),     QT_TRANSLATE_NOOP("DNURBS", "Cell Size"),    QT_TRANSLATE_NOOP("DNURBS", "Stiffness"),
        QT_TRANSLATE_NOOP("DNURBS", "Shrink"),        QT_TRANSLATE_NOOP("DNURBS", "Force"),        QT_TRANSLATE_NOOP("DNURBS", "Body"),
    };
    return w;
}

}  // namespace dn::nodes::kindlib
