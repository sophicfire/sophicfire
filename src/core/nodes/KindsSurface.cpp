// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Surface and polysurface nodes (docs/commands/nodes.md, 节点 › 曲面): evaluating a surface at (u, v), its domain,
// iso curves, a grid of points on it, areas and volumes with their centroids, the closest point, taking a polysurface
// apart and bounding boxes. (u, v) are normalized: 0 to 1 across the surface, whatever its own parameters.
// Areas and volumes are the core's exact ones (Measure.h), as Area and Volume give.
#include <algorithm>
#include <cmath>

#include "core/BoundingBox.h"
#include "core/Measure.h"
#include "core/PointsFromObjects.h"
#include "core/SurfaceTools.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

namespace dn::nodes::kindlib {

namespace {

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

// The surface's own parameters of normalized (u, v).
void own(const ON_Surface& s, double nu, double nv, double& u, double& v)
{
    u = s.Domain(0).ParameterAt(nu);
    v = s.Domain(1).ParameterAt(nv);
}

// The frame at (u, v), its normal pointing the way the face points.
ON_Plane frameAt(const ON_BrepFace& f, double u, double v)
{
    ON_Plane p;
    if (!f.FrameAt(u, v, p)) {
        p = ON_Plane::World_xy;
        p.origin = f.PointAt(u, v);
    }
    if (f.m_bRev) p.Flip();
    p.UpdateEquation();
    return p;
}

}  // namespace

std::vector<NodeKind> surfaceKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("srf.plane", "Plane Surface", "Surface");
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Width", Type::Number, num(10)), in("Height", Type::Number, num(10))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const double w = number(a.in[1]), h = number(a.in[2]);
            if (w <= ON_ZERO_TOLERANCE || h <= ON_ZERO_TOLERANCE) {
                error = tr("Width and Height must be more than zero.");
                return false;
            }
            // Centred on the plane's origin.
            ON_PlaneSurface ps(planeOf(a.in[0]));
            ps.SetExtents(0, ON_Interval(-w / 2, w / 2), true);
            ps.SetExtents(1, ON_Interval(-h / 2, h / 2), true);
            a.out[0].push_back(geometry(ps.BrepForm()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("srf.eval", "Evaluate Surface", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("U", Type::Number, num(0.5)), in("V", Type::Number, num(0.5))};
        k.outputs = {out("Point", Type::Point), out("Normal", Type::Vector), out("Frame", Type::Plane)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceOf(a, 0, keep, error);
            if (!f) return false;
            double u, v;
            const double nu = number(a.in[1]), nv = number(a.in[2]);
            // Outside 0 to 1 the surface is extended past its edge: say so (once per node) rather than quietly.
            if (!(nu >= -1e-9 && nu <= 1 + 1e-9 && nv >= -1e-9 && nv <= 1 + 1e-9)) {
                const std::string w = tr("U and V run from 0 to 1 across the surface: outside that the point lies on the "
                                         "surface extended past its edge.");
                if (std::find(a.warnings.begin(), a.warnings.end(), w) == a.warnings.end()) a.warnings.push_back(w);
            }
            own(*f, nu, nv, u, v);
            const ON_Plane p = frameAt(*f, u, v);
            a.out[0].push_back(Value::point(p.origin));
            a.out[1].push_back(Value::vector(p.zaxis));
            a.out[2].push_back(Value::plane(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("srf.domain", "Surface Domain", "Surface");
        k.inputs = {in("Surface", Type::Geometry)};
        k.outputs = {out("U Start", Type::Number), out("U End", Type::Number), out("V Start", Type::Number), out("V End", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceOf(a, 0, keep, error);
            if (!f) return false;
            for (int d = 0; d < 2; ++d) {
                a.out[size_t(2 * d)].push_back(Value::number(f->Domain(d)[0]));
                a.out[size_t(2 * d + 1)].push_back(Value::number(f->Domain(d)[1]));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("srf.iso", "Iso Curve", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("Parameter", Type::Number, num(0.5)), in("Along V", Type::Boolean, boolean(false))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceOf(a, 0, keep, error);
            if (!f) return false;
            // Along U (the default): the curve runs in u at v = Parameter; along V: in v at u = Parameter. The whole
            // untrimmed surface's iso curve.
            const bool alongV = yes(a.in[2]);
            const double c = f->Domain(alongV ? 0 : 1).ParameterAt(number(a.in[1]));
            std::unique_ptr<ON_Curve> iso(f->IsoCurve(alongV ? 1 : 0, c));
            if (!iso) {
                error = tr("The surface has no iso curve there.");
                return false;
            }
            a.out[0].push_back(geometry(std::move(iso)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("srf.divide", "Divide Surface", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("U Count", Type::Integer, integer(10)), in("V Count", Type::Integer, integer(10))};
        k.outputs = {out("Points", Type::Point), out("Normals", Type::Vector), out("U", Type::Number), out("V", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceOf(a, 0, keep, error);
            if (!f) return false;
            const long long nu = integerOf(a.in[1]), nv = integerOf(a.in[2]);
            if (nu < 1 || nv < 1 || (nu + 1) * (nv + 1) > 1000000) {
                error = tr("U Count and V Count must be 1 or more, at most a million points in all.");
                return false;
            }
            // N-B: (U Count + 1) x (V Count + 1) points, a branch per U column (v running along it). A graph saved before
            // version 3 (joinRuns) keeps the old order: row by row in v, u running fastest, all in one list.
            const bool rows = a.joinRuns;
            for (long long jj = 0; jj <= (rows ? nv : nu); ++jj)
                for (long long ii = 0; ii <= (rows ? nu : nv); ++ii) {
                    const long long i = rows ? ii : jj, j = rows ? jj : ii;
                    const double s = double(i) / double(nu), t = double(j) / double(nv);
                    double u, v;
                    own(*f, s, t, u, v);
                    const ON_Plane p = frameAt(*f, u, v);
                    a.out[0].push_back(Value::point(p.origin));
                    a.out[1].push_back(Value::vector(p.zaxis));
                    a.out[2].push_back(Value::number(s));
                    a.out[3].push_back(Value::number(t));
                }
            if (!rows)
                for (size_t o = 0; o < 4; ++o) a.group(o, std::vector<size_t>(size_t(nu + 1), size_t(nv + 1)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("srf.closest", "Closest Point on Surface", "Surface");
        k.inputs = {in("Point", Type::Point, point(0, 0, 0)), in("Surface", Type::Geometry)};
        k.outputs = {out("Point", Type::Point), out("U", Type::Number), out("V", Type::Number), out("Distance", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepOf(a.in[1], keep);
            if (!b || !b->m_F.Count()) {
                error = tr("Surface takes a surface.");
                return false;
            }
            const ON_3dPoint p = pointOf(a.in[0]);
            ON_3dPoint q;
            if (!closestPointOn(*b, p, q)) {
                error = tr("No closest point was found.");
                return false;
            }
            // Its (u, v) on the face it lies on, normalized.
            double bestU = 0, bestV = 0, best = ON_DBL_MAX;
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                const ON_BrepFace& f = b->m_F[fi];
                double u, v;
                const double d = nearestOnSurface(f, q, u, v);
                if (d < best) best = d, bestU = f.Domain(0).NormalizedParameterAt(u), bestV = f.Domain(1).NormalizedParameterAt(v);
            }
            a.out[0].push_back(Value::point(q));
            a.out[1].push_back(Value::number(bestU));
            a.out[2].push_back(Value::number(bestV));
            a.out[3].push_back(Value::number(p.DistanceTo(q)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("srf.area", "Area", "Surface");
        k.inputs = {in("Geometry", Type::Geometry)};
        k.outputs = {out("Area", Type::Number), out("Centroid", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            MassProperties m;
            if (const ON_Brep* b = brepOf(a.in[0], keep)) m = brepAreaProperties(*b);
            else if (const auto* mesh = ON_Mesh::Cast(geometryOf(a.in[0]))) m = meshAreaProperties(*mesh);
            else if (const auto* c = curveOf(a.in[0])) {
                if (!curveAreaProperties(*c, tolerance(a.ctx), m)) {
                    error = tr("The curve must be closed and planar.");
                    return false;
                }
            } else {
                error = tr("Area takes a surface, polysurface, mesh or closed planar curve.");
                return false;
            }
            a.out[0].push_back(Value::number(m.size));
            a.out[1].push_back(Value::point(m.centroid()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("srf.volume", "Volume", "Surface");
        k.inputs = {in("Geometry", Type::Geometry)};
        k.outputs = {out("Volume", Type::Number), out("Centroid", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            MassProperties m;
            if (const ON_Brep* b = brepOf(a.in[0], keep)) {
                if (!b->IsSolid()) {
                    error = tr("Only a closed polysurface or mesh has a volume.");
                    return false;
                }
                m = brepVolumeProperties(*b);
            } else if (const auto* mesh = ON_Mesh::Cast(geometryOf(a.in[0]))) {
                if (!mesh->IsClosed()) {
                    error = tr("Only a closed polysurface or mesh has a volume.");
                    return false;
                }
                m = meshVolumeProperties(*mesh);
            } else {
                error = tr("Volume takes a closed polysurface or mesh.");
                return false;
            }
            a.out[0].push_back(Value::number(std::abs(m.size)));
            a.out[1].push_back(Value::point(m.centroid()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("srf.deconstruct", "Deconstruct Polysurface", "Surface");
        k.inputs = {in("Polysurface", Type::Geometry)};
        k.outputs = {out("Faces", Type::Geometry), out("Edges", Type::Geometry), out("Vertices", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepOf(a.in[0], keep);
            if (!b) {
                error = tr("Polysurface takes a surface or polysurface.");
                return false;
            }
            for (int i = 0; i < b->m_F.Count(); ++i)
                if (ON_Brep* f = b->DuplicateFace(i, false)) a.out[0].push_back(geometry(f));
            for (int i = 0; i < b->m_E.Count(); ++i)
                if (ON_Curve* c = b->m_E[i].DuplicateCurve()) a.out[1].push_back(geometry(c));
            for (int i = 0; i < b->m_V.Count(); ++i) a.out[2].push_back(Value::point(b->m_V[i].point));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("srf.bbox", "Bounding Box", "Surface");
        // Card NODEGAP: Union gives one box round the whole list (a branch) instead of one per item, so the list is taken
        // whole; with Union off it gives one box per item as before.
        k.inputs = {whole("Geometry", Type::Any), in("Union", Type::Boolean, boolean(false))};
        k.outputs = {out("Box", Type::Geometry), out("Min", Type::Point), out("Max", Type::Point), out("Center", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_BoundingBox> each;
            ON_BoundingBox all;
            for (const Value& v : a.in[0]) {
                ON_BoundingBox bb;
                if (const ON_3dPoint* p = v.asPoint()) bb.Set(*p, false);
                else if (const ON_Geometry* g = geometryOf(v)) bb = g->BoundingBox();
                if (!bb.IsValid()) {
                    error = tr("Bounding Box takes geometry or a point.");
                    return false;
                }
                each.push_back(bb);
                all.Union(bb);
            }
            if (each.empty()) {
                error = tr("Bounding Box takes geometry or a point.");
                return false;
            }
            if (yes(a.in[1])) each = {all};
            bool single = false;
            for (const ON_BoundingBox& bb : each) {
                // A flat box (a planar curve or surface lying in a world plane) comes out as its rectangle, one along a
                // line as that line, as the BoundingBox command makes them; a point alone has no box.
                BoxShape shape = boxShape(bb, ON_Plane::World_xy, tolerance(a.ctx));
                for (auto& g : shape.shapes) a.out[0].push_back(geometry(std::move(g)));
                single = single || shape.shapes.empty();
                a.out[1].push_back(Value::point(bb.m_min));
                a.out[2].push_back(Value::point(bb.m_max));
                a.out[3].push_back(Value::point(bb.Center()));
            }
            if (single && a.item == 0) a.warnings.push_back(tr("A single point: no box, only its corners."));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

}  // namespace dn::nodes::kindlib
