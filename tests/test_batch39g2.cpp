// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39G2 (docs/commands/batch39_plan.md): reference_image op=measure along a known direction, and the seams the
// overlay draws where faces join smoothly. Here the core's side: a plate's thickness seen from above at a slant, read
// across the view (short by the slant's cosine) and along z (exact), with a pinhole camera of its own; and a box with
// one edge filleted: its two seams with the neighbouring faces told from its creases. The MCP side is tested live on
// DNURBS's own renders (tests/mcp/test_batch39g2_live.py).
#include <cmath>
#include <vector>

#include "core/FilletEdge.h"
#include "core/ImageMeasure.h"
#include "core/Picking.h"
#include "testing.h"

namespace {

struct Cam39g2 {
    ON_3dPoint eye;
    ON_3dVector fwd, right, up;
    double focal = 1200, w = 1000, h = 800;
    Cam39g2(const ON_3dPoint& e, const ON_3dPoint& target) : eye(e)
    {
        fwd = target - e;
        fwd.Unitize();
        right = ON_CrossProduct(fwd, ON_3dVector(0, 0, 1));
        right.Unitize();
        up = ON_CrossProduct(right, fwd);
    }
    ON_2dPoint project(const ON_3dPoint& p) const
    {
        const ON_3dVector v = p - eye;
        const double z = v * fwd;
        return ON_2dPoint(w / 2 + focal * (v * right) / z, h / 2 - focal * (v * up) / z);
    }
    ON_Line ray(const ON_2dPoint& q) const
    {
        return ON_Line(eye, eye + fwd + right * ((q.x - w / 2) / focal) + up * ((h / 2 - q.y) / focal));
    }
};

// Where a ray meets the plane through `p` facing along the ray through `p` (op=measure's at=).
ON_3dPoint onFacing(const Cam39g2& cam, const ON_3dPoint& p, const ON_2dPoint& q)
{
    ON_3dVector n = p - cam.eye;
    n.Unitize();
    const ON_Line r = cam.ray(q);
    double t = 0;
    ON_Intersect(r, ON_Plane(p, n), &t);
    return r.PointAt(t);
}

}  // namespace

// A 6 mm plate's vertical edge from 45 and 30 degrees above: across the view it reads about 6 cos(slant); along z it
// reads 6; a segment drawn another way is told by its angle.
TEST(batch39g2_length_along)
{
    for (double elev : {45.0, 30.0}) {
        const double e = elev * ON_PI / 180;
        const ON_3dPoint corner(30, -20, 0), top(30, -20, 6);
        const Cam39g2 cam(ON_3dPoint(30 - 250 * std::cos(e) * 0.6, -20 - 250 * std::cos(e) * 0.8, 250 * std::sin(e)), ON_3dPoint(0, 0, 3));
        const ON_2dPoint a = cam.project(top), b = cam.project(corner);
        // Across the view (the plane facing the camera through the top corner): short by about the slant.
        const ON_3dPoint A = onFacing(cam, top, a), B = onFacing(cam, top, b);
        const double across = A.DistanceTo(B);
        CHECK(across < 6 * 0.95);
        CHECK(std::fabs(across - 6 * std::cos(e)) < 0.6);
        // Along z: exact, and the ray meets the line.
        const auto r = dn::lengthAlong(A, ON_3dVector(0, 0, 1), cam.ray(b));
        CHECK(r && std::fabs(std::fabs(r->along) - 6) < 1e-6 && r->miss < 1e-6);
        // Rounded to whole pixels, as a client reads them: still within 5 % for a plate this large on the image.
        const ON_2dPoint ar(std::round(a.x), std::round(a.y)), br(std::round(b.x), std::round(b.y));
        const auto rr = dn::lengthAlong(onFacing(cam, top, ar), ON_3dVector(0, 0, 1), cam.ray(br));
        CHECK(rr && std::fabs(std::fabs(rr->along) - 6) < 0.3);
    }
    // Looking straight down z: no length along z can be read.
    CHECK(!dn::lengthAlong(ON_3dPoint(0, 0, 0), ON_3dVector(0, 0, 1), ON_Line(ON_3dPoint(0, 0, 300), ON_3dPoint(0, 0, 0))));
    // Angles on the image: the same way (either sign) 0, square 90, a point 90.
    CHECK(std::fabs(dn::imageAngleDeg(ON_2dVector(0, 10), ON_2dVector(0, -3))) < 1e-9);
    CHECK(std::fabs(dn::imageAngleDeg(ON_2dVector(10, 0), ON_2dVector(0, 3)) - 90) < 1e-9);
    CHECK(std::fabs(dn::imageAngleDeg(ON_2dVector(10, 10), ON_2dVector(0, 3)) - 45) < 1e-9);
    CHECK(dn::imageAngleDeg(ON_2dVector(0, 0), ON_2dVector(0, 3)) == 90);
}

// A box: creases only. One edge filleted: the fillet's two seams with its neighbours are smooth joins, the rest
// creases; every edge is one or the other.
TEST(batch39g2_smooth_joins)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0),   ON_3dPoint(100, 0, 0),  ON_3dPoint(100, 60, 0),  ON_3dPoint(0, 60, 0),
                       ON_3dPoint(0, 0, 40),  ON_3dPoint(100, 0, 40), ON_3dPoint(100, 60, 40), ON_3dPoint(0, 60, 40)};
    std::shared_ptr<const ON_Geometry> box(ON_BrepBox(c));
    CHECK(box);
    if (!box) return;
    CHECK(dn::cachedSmoothJoinEdges(box)->empty());
    CHECK(dn::cachedCreaseEdges(box)->size() == 12);
    const auto* b = ON_Brep::Cast(box.get());
    // The edge along x at the top front (y 0, z 40).
    int edge = -1;
    for (int i = 0; i < b->m_E.Count(); ++i) {
        const ON_3dPoint p = b->m_E[i].PointAt(b->m_E[i].Domain().Mid());
        if (std::fabs(p.y) < 1e-6 && std::fabs(p.z - 40) < 1e-6) edge = i;
    }
    CHECK(edge >= 0);
    dn::FilletResult r = dn::filletEdges(*b, {edge}, 8, 0.001);
    CHECK(r.brep && r.failed.empty());
    if (!r.brep) return;
    const int edges = r.brep->m_E.Count();
    std::shared_ptr<const ON_Geometry> filleted(r.brep.release());
    const auto joins = dn::cachedSmoothJoinEdges(filleted);
    CHECK(joins->size() == 2);
    CHECK(int(joins->size() + dn::cachedCreaseEdges(filleted)->size()) == edges);
    // A curve has none.
    std::shared_ptr<const ON_Geometry> line(new ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    CHECK(dn::cachedSmoothJoinEdges(line)->empty());
}
