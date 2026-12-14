// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The shared nearest point of a surface (src/core/SurfaceTools.h): it must not stop at a wrong place far from a curved
// surface (found while making ClosestPt, batch 2: the plain Gauss-Newton step overshot and ended on the domain's edge).
#include <cmath>
#include <memory>

#include "core/Rebuild.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
}  // namespace

TEST(nearest_on_surface_far_from_a_sphere)
{
    // Radius 5, the point 15.5 from the centre: the nearest place is 10.5 away, on the line to the centre.
    std::unique_ptr<ON_Brep> sp(ON_BrepSphere(ON_Sphere(P(0, 0), 5)));
    const ON_Surface& s = *sp->m_F[0].SurfaceOf();
    for (const ON_3dPoint& p : {P(15.5, 0, 0), P(-9, 9, 9), P(0, 0.2, -15.5), P(11, -11, 0.3)}) {
        double u = 0, v = 0;
        const double d = dn::nearestOnSurface(s, p, u, v);
        const double want = p.DistanceTo(P(0, 0)) - 5;
        CHECK(std::abs(d - want) < 1e-9 && std::abs(s.PointAt(u, v).DistanceTo(p) - d) < 1e-12);
        // From a poor seed (the far side) the seeded search still never ends further away than where it started.
        double su = s.Domain(0).Min(), sv = s.Domain(1).Mid();
        const double from = s.PointAt(su, sv).DistanceTo(p);
        CHECK(dn::nearestOnSurfaceSeeded(s, p, su, sv) <= from + 1e-12);
    }
    // A NURBS sphere (rational) the same.
    ON_NurbsSurface ns;
    s.GetNurbForm(ns);
    double u = 0, v = 0;
    CHECK(std::abs(dn::nearestOnSurface(ns, P(15.5, 0, 0), u, v) - 10.5) < 1e-9);
}

TEST(nearest_on_surface_torus_and_near)
{
    // A torus (major 10, tube 3): a point above the tube's top circle, and one in the hole's middle (every place on
    // the inner equator is equally near: 7 away).
    ON_Surface* t = ON_Torus(ON_Plane::World_xy, 10, 3).RevSurfaceForm();
    std::unique_ptr<ON_Surface> keep(t);
    double u = 0, v = 0;
    CHECK(std::abs(dn::nearestOnSurface(*t, P(10, 0, 20), u, v) - 17) < 1e-9);
    CHECK(std::abs(dn::nearestOnSurface(*t, P(0, 0, 0), u, v) - 7) < 1e-9);
    // On the surface: distance 0, the same place.
    const ON_3dPoint on = t->PointAt(t->Domain(0).ParameterAt(0.3), t->Domain(1).ParameterAt(0.7));
    CHECK(dn::nearestOnSurface(*t, on, u, v) < 1e-9 && t->PointAt(u, v).DistanceTo(on) < 1e-9);
}
