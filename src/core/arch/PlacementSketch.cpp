// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50C (docs/commands/batch50_components.md "50C", components.md section 8): Sketch windows and doors as placed
// components on Sketch hosts. Their opening and frame are made by the Sketch tool itself (s1001::cutWindowOrDoor, the
// type's recipe sketch.through_wall), so a window SketchWindow makes is the very geometry it always made; placement
// keeps it where it is said to be. When a Sketch tool edits the host (push / pull a wall face: it writes the model
// back without the host's record of its uncut form), each opening is found where the edit took it and filled again, so
// the host has its form back and the window is cut again where it went. core/arch/PlacementModel.h.
#include <algorithm>
#include <cmath>

#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ComponentBuild.h"
#include "core/arch/PlacementModel.h"

namespace dn::place::detail {

namespace {

// A point in a frame's coordinates (x across, y up, z out).
ON_3dPoint local(const ON_Plane& F, const ON_3dPoint& p)
{
    const ON_3dVector d = p - F.origin;
    return ON_3dPoint(d * F.xaxis, d * F.yaxis, d * F.zaxis);
}

}  // namespace

bool viaSketch(const component::Type& t) { return t.builder == "sketch.through_wall"; }

bool sketchCut(const Document& doc, SketchModel& m, const component::Type& t, const json::Value& sizes, const Landing& l, SketchModel& frame,
               std::string& why)
{
    component::Values vals = valuesOf(doc, t, sizes);
    vals.num["width"] = l.w, vals.num["height"] = l.h;
    component::SketchTarget g;
    g.out = &m;
    g.frameOut = &frame;
    g.face = m.faceAt(l.frame.origin + (l.h / 2) * l.frame.yaxis + (l.u0 + l.u1) / 2 * l.frame.xaxis);
    if (g.face < 0) {
        // Just off the face (a landing a hair away from the plane): the face whose plane is nearest, holding the point.
        double best = 1e300;
        const ON_3dPoint c = l.frame.origin + (l.h / 2) * l.frame.yaxis;
        for (int f = 0; f < int(m.faces().size()); ++f) {
            if (!m.faces()[size_t(f)].alive || m.faces()[size_t(f)].normal * l.frame.zaxis < 0.999) continue;
            const ON_Plane pl = m.facePlane(f);
            const double d = std::abs(pl.DistanceTo(c));
            if (d < best && d < 100 * m.tolerance() && m.pointInFace(f, pl.ClosestPointTo(c))) best = d, g.face = f;
        }
    }
    if (g.face < 0) {
        why = "there is no wall face of the Sketch host there";
        return false;
    }
    g.at = l.frame.origin;
    g.left = g.right = g.sill = -1;  // centred on the landing, its bottom at the landing's height
    g.unit = arch::mm(doc, 1);
    s1001::Placed placed;
    g.placed = &placed;
    const component::Built b = component::buildSketch(t, vals, g);
    if (!b.ok) {
        why = b.why;
        return false;
    }
    return true;
}

bool findSketchOpening(const SketchModel& m, const ON_Plane& old, double w, double h, double reach, ON_Plane& now, double& thickness)
{
    const double tol = std::max(m.tolerance(), 1e-9);
    const ON_3dVector N = old.zaxis;
    const ON_3dPoint mid = old.origin + (h / 2) * old.yaxis;
    auto inAnyFace = [&](const ON_3dPoint& p, const ON_3dVector& n, int* which) {
        for (int f = 0; f < int(m.faces().size()); ++f) {
            const auto& F = m.faces()[size_t(f)];
            if (!F.alive || F.normal * n < 0.999) continue;
            const ON_Plane pl = m.facePlane(f);
            if (std::abs(pl.DistanceTo(p)) > 10 * tol) continue;
            if (m.pointInFace(f, p)) {
                if (which) *which = f;
                return true;
            }
        }
        return false;
    };
    // The front: a face looking the same way whose plane the old middle, pushed along the normal, meets, with the
    // opening's middle a hole in it and the wall beside the opening in it.
    double bestD = 1e300;
    ON_3dPoint front = ON_3dPoint::UnsetPoint;
    for (int f = 0; f < int(m.faces().size()); ++f) {
        const auto& F = m.faces()[size_t(f)];
        if (!F.alive || F.normal * N < 0.999) continue;
        const double d = m.facePlane(f).DistanceTo(mid);  // + : the old middle is outside the face's plane
        if (std::abs(d) > reach || std::abs(d) >= bestD) continue;
        const ON_3dPoint c = mid - d * N;
        if (inAnyFace(c, N, nullptr)) continue;  // no hole there
        const double beside = w / 2 + std::max(20 * tol, 0.02 * w);
        if (!m.pointInFace(f, c + beside * old.xaxis) && !m.pointInFace(f, c - beside * old.xaxis) && !m.pointInFace(f, c + (h / 2 + beside) * old.yaxis))
            continue;
        bestD = std::abs(d), front = c;
    }
    if (!front.IsValid()) return false;
    // The back: the nearest face looking the other way behind it, with the opening a hole in it too.
    double t = 1e300;
    for (int f = 0; f < int(m.faces().size()); ++f) {
        const auto& F = m.faces()[size_t(f)];
        if (!F.alive || F.normal * N > -0.999) continue;
        const double d = -m.facePlane(f).DistanceTo(front);  // distance behind the front (the back face looks along -N)
        if (!(d > 10 * tol) || d >= t) continue;
        const ON_3dPoint c = front - d * N;
        if (inAnyFace(c, -N, nullptr)) continue;
        t = d;
    }
    if (!(t < 1e299)) return false;
    now = old;
    now.origin = front - (h / 2) * old.yaxis;
    now.UpdateEquation();
    thickness = t;
    return true;
}

bool fillSketchOpening(SketchModel& m, const ON_Plane& F, double w, double h, double t, bool door)
{
    const double tol = std::max(m.tolerance(), 1e-9) * 10;
    auto inBox = [&](const ON_3dPoint& p) {
        const ON_3dPoint q = local(F, p);
        return q.x > -w / 2 - tol && q.x < w / 2 + tol && q.y > -tol && q.y < h + tol && q.z > -t - tol && q.z < tol;
    };
    // The reveals: faces across the wall (normal square to it) lying wholly on the opening's sides.
    int reveals = 0;
    for (int f = 0; f < int(m.faces().size()); ++f) {
        const auto& Fc = m.faces()[size_t(f)];
        if (!Fc.alive || std::abs(Fc.normal * F.zaxis) > 0.01) continue;
        bool all = true;
        for (int v : Fc.outer) all = all && inBox(m.point(v));
        if (!all) continue;
        m.deleteFace(f);
        ++reveals;
    }
    if (reveals < 2) return false;
    // The edges left with no face inside the opening (through the wall, and where an edit split the reveals).
    auto dropLoose = [&] {
        for (int e = 0; e < int(m.edges().size()); ++e) {
            const auto& E = m.edges()[size_t(e)];
            if (E.alive && m.facesOfEdge(e).empty() && inBox(m.point(E.v[0])) && inBox(m.point(E.v[1]))) m.deleteEdge(e);
        }
    };
    dropLoose();
    auto P = [&](double x, double y, double z) { return F.origin + x * F.xaxis + y * F.yaxis + z * F.zaxis; };
    // A cap through every point already lying on its sides (an edit may have split the edges round the opening), so its
    // edges are the very edges of the faces round it.
    auto cap = [&](const std::vector<ON_3dPoint>& c, const ON_3dVector& n) {
        std::vector<ON_3dPoint> loop;
        for (size_t i = 0; i < c.size(); ++i) {
            const ON_3dPoint a = c[i], b = c[(i + 1) % c.size()];
            const ON_3dVector d = b - a;
            const double L = d.Length();
            std::vector<std::pair<double, ON_3dPoint>> on;
            for (const auto& v : m.vertices()) {
                if (!v.alive) continue;
                const double s2 = (v.p - a) * d / (L * L);
                if (s2 <= 1e-9 || s2 >= 1 - 1e-9) continue;
                if ((a + s2 * d).DistanceTo(v.p) < tol) on.push_back({s2, v.p});
            }
            std::sort(on.begin(), on.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
            loop.push_back(a);
            for (const auto& [s2, p] : on) loop.push_back(p);
        }
        return m.addFaceRaw(loop, {}, n);
    };
    std::vector<int> caps;
    caps.push_back(cap({P(-w / 2, 0, 0), P(w / 2, 0, 0), P(w / 2, h, 0), P(-w / 2, h, 0)}, F.zaxis));
    caps.push_back(cap({P(-w / 2, 0, -t), P(-w / 2, h, -t), P(w / 2, h, -t), P(w / 2, 0, -t)}, -F.zaxis));
    // A door's foot: closed already when the face under the wall runs on under the opening (the Sketch tool leaves it
    // whole and floors the opening with a face of its own, gone with the reveals).
    bool footClosed = false;
    const ON_3dPoint foot = P(0, 0, -t / 2);
    for (int f = 0; f < int(m.faces().size()) && door; ++f)
        if (m.faces()[size_t(f)].alive && m.faces()[size_t(f)].normal * -F.yaxis > 0.999 && std::abs(m.facePlane(f).DistanceTo(foot)) < tol &&
            m.pointInFace(f, foot))
            footClosed = true;
    if (door && !footClosed) caps.push_back(cap({P(-w / 2, 0, 0), P(-w / 2, 0, -t), P(w / 2, 0, -t), P(w / 2, 0, 0)}, -F.yaxis));
    for (int c : caps)
        if (c < 0) return false;
    // Each cap merged into the face round it (the edges between them go).
    for (int pass = 0; pass < 4; ++pass) {
        bool any = false;
        for (int e = 0; e < int(m.edges().size()); ++e) {
            const auto& E = m.edges()[size_t(e)];
            if (!E.alive || !inBox(m.point(E.v[0])) || !inBox(m.point(E.v[1]))) continue;
            const auto fs = m.facesOfEdge(e);
            if (fs.size() != 2 || !m.coplanar(fs[0], fs[1]) || m.faces()[size_t(fs[0])].normal * m.faces()[size_t(fs[1])].normal < 0.999) continue;
            if (m.deleteEdge(e)) any = true;
        }
        if (!any) break;
    }
    dropLoose();
    return true;
}

}  // namespace dn::place::detail
