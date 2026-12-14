// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/SdfNurbs.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <atomic>
#include <iterator>
#include <future>
#include <map>

#include "core/ClosestBetween.h"
#include "core/Measure.h"
#include "core/QuadRemesh.h"
#include "core/SolidOrientation.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDShape.h"

namespace dn {

namespace {

double uniformScale(const ON_Xform& x)
{
    const double det = x.m_xform[0][0] * (x.m_xform[1][1] * x.m_xform[2][2] - x.m_xform[1][2] * x.m_xform[2][1]) -
                       x.m_xform[0][1] * (x.m_xform[1][0] * x.m_xform[2][2] - x.m_xform[1][2] * x.m_xform[2][0]) +
                       x.m_xform[0][2] * (x.m_xform[1][0] * x.m_xform[2][1] - x.m_xform[1][1] * x.m_xform[2][0]);
    const double s = std::cbrt(std::abs(det));
    return s > 1e-12 ? s : 1.0;
}

// The field's gradient (central differences, `e` apart) in the tree's space.
ON_3dVector gradient(const SdfTree& t, const ON_3dPoint& p, double e)
{
    return ON_3dVector(sdfDistance(t, p + ON_3dVector(e, 0, 0)) - sdfDistance(t, p - ON_3dVector(e, 0, 0)),
                       sdfDistance(t, p + ON_3dVector(0, e, 0)) - sdfDistance(t, p - ON_3dVector(0, e, 0)),
                       sdfDistance(t, p + ON_3dVector(0, 0, e)) - sdfDistance(t, p - ON_3dVector(0, 0, e))) /
           (2 * e);
}

// The distance to the surface to first order (the value over the gradient's length), the tree's space.
double firstOrder(const SdfTree& t, const ON_3dPoint& p, double e)
{
    const double d = sdfDistance(t, p);
    const double g = gradient(t, p, e).Length();
    return g > 0.2 ? d / g : d;
}

// A point put on the surface: Newton steps along the gradient (each no more than `most`), kept where it was when
// they run away.
ON_3dPoint onSurface(const SdfTree& t, ON_3dPoint p, double e, double most)
{
    const ON_3dPoint start = p;
    for (int i = 0; i < 6; ++i) {
        const double d = sdfDistance(t, p);
        if (std::abs(d) < 1e-3 * e) break;
        const ON_3dVector g = gradient(t, p, e);
        const double gg = g * g;
        if (gg < 1e-12) break;
        ON_3dVector step = (-d / gg) * g;
        if (step.Length() > most) step *= most / step.Length();
        p += step;
    }
    return p.DistanceTo(start) > 3 * most ? start : p;
}

// One way of making it: quads (hard edges above `hard` degrees, 0 none; `more` times the quads asked), their points
// put on the field, the SubD fitted through them, NURBS patches, the deviation and volume.
SdfNurbsResult attempt(const SdfObject& o, const ON_Mesh& mesh, const SdfNurbsSettings& s, double tol, double size, int resolution,
                       double hard, double more, const std::atomic<bool>* stop = nullptr)
{
    SdfNurbsResult r;
    // Card 39C2: a way no longer wanted (an earlier one was close enough) stops after the step it is in.
    auto stopped = [&] { return stop && stop->load() ? (r.why = "Not needed.", true) : false; };
    QuadRemeshSettings qs;
    qs.targetQuads = std::clamp(int(std::lround(s.quads * more)), 20, 100000);
    qs.detectHardEdges = hard > 0;
    if (hard > 0) qs.hardAngle = hard;
    if (stopped()) return r;
    const QuadRemeshResult qr = quadRemesh(mesh, qs);
    if (stopped()) return r;
    if (!qr.ok) {
        r.why = qr.why.empty() ? "The quads could not be laid out." : qr.why;
        return r;
    }
    r.net = describeQuality(quadMeshQuality(qr.pts, qr.faces)) + "; creases " + std::to_string(qr.creases.size()) + ", corners " + std::to_string(qr.corners.size()) + " of " + std::to_string(qr.sharpCorners);
    SubDNet net;
    net.pts = qr.pts;
    net.faces = qr.faces;
    net.creases = qr.creases;
    net.corners = qr.corners;
    net.compact();  // points no face uses would leave the SubD's vertices and the net's out of step
    if (!subdOfNet(net, nullptr, &r.why)) {
        if (r.why.empty()) r.why = "The quads do not make a SubD.";
        return r;
    }
    const double cell = size / std::max(resolution, 8);
    const double e = std::max(1e-4 * cell, 1e-9);
    std::vector<ON_3dPoint> target(net.pts.size());
    // Hard edges QuadRemesh missed (it marks them from the mesh, whose cut corners can split a 90-degree edge into two
    // smaller turns): an edge of the net whose two faces face ways more than 50 degrees apart on the field (its normal at
    // each face's middle) is a crease too; a point where three or more creases meet a corner.
    if (hard > 0) {
        std::vector<ON_3dVector> fn(net.faces.size());
        for (size_t f = 0; f < net.faces.size(); ++f) {
            ON_3dPoint c(0, 0, 0);
            for (int v : net.faces[f]) c += net.pts[size_t(v)];
            c /= double(net.faces[f].size());
            const ON_3dPoint on = onSurface(o.tree, c, e, cell);
            ON_3dVector g = gradient(o.tree, on, e);
            g.Unitize();
            fn[f] = g;
        }
        std::map<std::pair<int, int>, std::vector<int>> edgeFaces;
        for (size_t f = 0; f < net.faces.size(); ++f) {
            const auto& F = net.faces[f];
            for (size_t k = 0; k < F.size(); ++k) edgeFaces[SubDNet::key(F[k], F[(k + 1) % F.size()])].push_back(int(f));
        }
        const double turn = std::cos(50.0 * ON_PI / 180.0);
        for (const auto& [edge, fs] : edgeFaces)
            if (fs.size() == 2 && fn[size_t(fs[0])] * fn[size_t(fs[1])] < turn) net.creases.insert(edge);
        std::vector<int> valence(net.pts.size(), 0);
        for (const auto& [a, b] : net.creases) ++valence[size_t(a)], ++valence[size_t(b)];
        for (size_t i = 0; i < valence.size(); ++i)
            if (valence[i] >= 3) net.corners.insert(int(i));
    }
    // Points on a hard edge stay where QuadRemesh put them (on the edge, as the mesh has it): moved along the gradient
    // they would slide onto one of the two faces and the crease would wobble.
    std::vector<char> onEdge(net.pts.size(), 0);
    for (const auto& [a, b] : net.creases) onEdge[size_t(a)] = onEdge[size_t(b)] = 1;
    for (int c : net.corners) onEdge[size_t(c)] = 1;
    for (size_t i = 0; i < net.pts.size(); ++i) target[i] = onEdge[i] ? net.pts[i] : onSurface(o.tree, net.pts[i], e, cell);
    net.pts = target;
    r.fitMiss = fitLimitPoints(net, target, std::vector<char>(net.pts.size(), 1), std::max(1, s.fitRounds), 1e-6 * size);
    if (!(r.fitMiss < ON_DBL_MAX)) {
        r.why = "The SubD could not be fitted to the field.";
        return r;
    }
    if (stopped()) return r;
    auto subd = subdOfNet(net, nullptr, &r.why);
    if (!subd) return r;
    std::string why;
    r.brep = subdToBrep(*subd, std::max(tol / std::max(uniformScale(o.toWorld), 1e-12), 1e-9), &r.fitted, &why);
    if (!r.brep) {
        r.why = why.empty() ? "The SubD could not be made NURBS." : why;
        return r;
    }
    r.brep->Transform(o.toWorld);
    orientSolidOutward(*r.brep);
    r.fitMiss *= uniformScale(o.toWorld);
    r.faces = r.brep->m_F.Count();
    if (stopped()) {
        r.brep.reset();
        return r;
    }
    r.deviation = sdfDeviation(o, brepSamplePoints(*r.brep));
    r.volume = brepVolume(*r.brep).value;
    return r;
}

}  // namespace

namespace {

std::string fmt(double v)
{
    char b[48];
    const double a = std::abs(v);
    std::snprintf(b, sizeof b, a != 0 && (a < 0.01 || a >= 1e6) ? "%.3g" : a < 10 ? "%.3f" : a < 1000 ? "%.2f" : "%.1f", v);
    return b;
}

}  // namespace

double sdfWorldDistance(const SdfObject& o, const ON_3dPoint& world)
{
    ON_Xform inv = o.toWorld;
    inv.Invert();
    ON_3dPoint q = world;
    q.Transform(inv);
    const ON_BoundingBox box = sdfBounds(o.tree);
    const double e = box.IsValid() ? std::max(1e-5 * box.Diagonal().Length(), 1e-9) : 1e-5;
    return firstOrder(o.tree, q, e) * uniformScale(o.toWorld);
}

SdfDeviation sdfDeviation(const SdfObject& o, const std::vector<ON_3dPoint>& world)
{
    SdfDeviation out;
    double sum = 0;
    for (const ON_3dPoint& p : world) {
        const double d = std::abs(sdfWorldDistance(o, p));
        if (!std::isfinite(d) || d > 1e20) continue;
        sum += d, ++out.samples;
        if (d > out.max || !out.at.IsValid()) out.max = d, out.at = p;
    }
    out.mean = out.samples ? sum / out.samples : 0;
    return out;
}

std::vector<ON_3dPoint> brepSamplePoints(const ON_Brep& b, int n)
{
    std::vector<ON_3dPoint> out;
    bool trimmed = false;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        if (!b.FaceIsSurface(f)) {
            trimmed = true;
            continue;
        }
        const ON_BrepFace& face = b.m_F[f];
        const ON_Interval u = face.Domain(0), v = face.Domain(1);
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                // Inside the patch (not on its edges, where the neighbours' samples would repeat).
                const double s = (i + 0.5) / n, t = (j + 0.5) / n;
                out.push_back(face.PointAt(u.ParameterAt(s), v.ParameterAt(t)));
            }
        // Its edges' middles too, where patches meet.
        out.push_back(face.PointAt(u.ParameterAt(0.5), v.Min()));
        out.push_back(face.PointAt(u.Min(), v.ParameterAt(0.5)));
    }
    if (trimmed) {
        const auto more = spreadPoints(b, 4000);
        out.insert(out.end(), more.begin(), more.end());
    }
    return out;
}

std::string SdfNurbsResult::text() const
{
    std::string s = "deviation from the SDF max " + fmt(deviation.max) + ", mean " + fmt(deviation.mean) + " (" +
                    std::to_string(deviation.samples) + " points)";
    if (sdfVolume > 0) {
        const double rel = 100.0 * (volume - sdfVolume) / sdfVolume;
        char pc[32];
        std::snprintf(pc, sizeof pc, "%+.2f %%", rel);
        s += "; volume " + fmt(volume) + " (SDF " + fmt(sdfVolume) + ", " + pc + ")";
    }
    return s;
}

SdfNurbsResult sdfToNurbs(const SdfObject& o, const SdfNurbsSettings& s, double tol, const std::function<bool(double)>& progress)
{
    SdfNurbsResult r;
    const ON_BoundingBox box = sdfBounds(o.tree);
    if (!box.IsValid()) {
        r.why = "The SDF object has no bounded shape.";
        return r;
    }
    const double size = box.Diagonal().Length();
    auto step = [&](double f) { return !progress || progress(f); };
    // 1. The field's surface as a fine mesh (the tree's space).
    SdfMeshSettings ms;
    ms.resolution = std::max(o.tree.resolution, 96);
    const ON_Mesh fine = sdfMesh(o.tree, ms);
    if (fine.FaceCount() == 0) {
        r.why = "The SDF object has no surface.";
        return r;
    }
    r.sdfVolume = meshVolume(fine) * std::pow(uniformScale(o.toWorld), 3);
    // The quads are laid on a lighter mesh (their points are put on the field itself afterwards).
    ms.resolution = s.resolution > 0 ? s.resolution : 64;
    // Card 77L: without the points moved onto the sharp edges: the thin faces that leaves where an edge fades into a blend
    // break the crease lines QuadRemesh follows (8 found of 100 on the box with a ball blended on).
    ms.sharpen = false;
    const ON_Mesh mesh = sdfMesh(o.tree, ms);
    if (!step(0.15)) return r.why = "Cancelled.", std::move(r);
    // 2.-5. The quads, the fitted SubD, the NURBS and its deviation, tried a few ways: QuadRemesh sometimes folds its
    // net where a hard edge fades into a blend (a box's edge running into a smooth join), and a patch there leaves the
    // field. So: hard edges at 70 degrees (a box's edges, the fading part soft; edges the field shows sharp added); at
    // 30; none. The first within 1 % of the object's size is kept, else the closest. Features smaller than a quad (a
    // blend of 1 round a hole) need more Quads to follow.
    struct Way {
        double hard;  // degrees; 0: no hard edges
        double more;  // times the quads
    };
    // Card 39C2: and a fourth, no hard edges with twice the quads: where a box's hard edge runs into a blend, the ways
    // with hard edges bulge out by a tenth of the box (the crease ending in the blend) and the soft way rounds the corner
    // off by the quads' size (0.8 for a box of 20 with a ball blended on); twice the quads halve that (0.49). Taken only
    // when the first three were not within 1 % (the earlier ways are looked at first).
    const Way ways[] = {{70, 1}, {30, 1}, {0, 1}, {0, 2}};
    const double good = 0.01 * size * uniformScale(o.toWorld);
    SdfNurbsResult best;
    best.why = "The quads could not be laid out.";
    int tries = 0;
    const auto started = std::chrono::steady_clock::now();
    std::string log;
    // Card 39C2: the ways run at the same time (each on its own thread; QuadRemesh, the fit and the NURBS touch nothing
    // shared) as far as memory allows: together at most about 1500 quads (a way of 500 quads takes about 250 MB), so a
    // model with many quads still runs them one after another. They are looked at in order as before, and a later batch
    // is started only when no earlier way was close enough. The box with a ball blended on took 22 s one after another.
    std::atomic<bool> enough{false};
    struct StopOnLeave {  // the ways still running stop after their step (and are waited for) however this ends
        std::atomic<bool>& f;
        ~StopOnLeave() { f = true; }
    };
    std::vector<std::future<std::pair<SdfNurbsResult, double>>> running(std::size(ways));
    StopOnLeave leave{enough};
    const double budget = 1500;
    size_t launched = 0;
    auto startBatch = [&] {
        double load = 0;
        while (launched < running.size()) {
            const Way w = ways[launched];
            const double q = s.quads * w.more;
            if (w.more > 1 && q > budget) {  // more quads than the budget: not tried (memory)
                ++launched;
                continue;
            }
            if (load > 0 && load + q > budget) break;
            load += q;
            running[launched++] = std::async(std::launch::async, [&, w] {
                const auto t0 = std::chrono::steady_clock::now();
                SdfNurbsResult t = attempt(o, mesh, s, tol, size, ms.resolution, w.hard, w.more, &enough);
                return std::pair<SdfNurbsResult, double>{std::move(t), std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()};
            });
        }
    };
    for (size_t wi = 0; wi < running.size(); ++wi) {
        const Way& w = ways[wi];
        if (!running[wi].valid()) startBatch();
        if (!running[wi].valid()) continue;  // not tried
        auto [t, secs] = running[wi].get();
        ++tries;
        char line[240];
        std::snprintf(line, sizeof line, "%shard %g, quads x%g: %s; ", "", w.hard, w.more,
                      t.brep ? ("max " + fmt(t.deviation.max) + " at " + fmt(t.deviation.at.x) + "," + fmt(t.deviation.at.y) + "," + fmt(t.deviation.at.z) + " " + t.net.substr(t.net.find("; creases"))).c_str() : t.why.c_str());
        log += line + std::string("(") + fmt(secs) + " s) ";
        if (!step(0.15 + 0.8 * tries / 4.0)) return r.why = "Cancelled.", std::move(r);
        if (!t.brep) {
            if (!best.brep) best.why = t.why;
            continue;
        }
        // A closed polysurface first (a net QuadRemesh left open is no solid), then the closer one.
        const bool solid = t.brep->IsSolid(), bestSolid = best.brep && best.brep->IsSolid();
        const bool better = !best.brep || (solid && !bestSolid) || (solid == bestSolid && t.deviation.max < best.deviation.max);
        if (better) best = std::move(t);
        if (best.brep->IsSolid() && best.deviation.max <= good) break;
        // Long enough: a closed result after 30 s is kept (an MCP call should not wait for ever).
        if (best.brep->IsSolid() && std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() > 30) break;
    }
    if (!best.brep) {
        r.why = best.why;
        return r;
    }
    best.sdfVolume = r.sdfVolume;
    best.tries = tries;
    best.log = log;
    r = std::move(best);
    step(1.0);
    return r;
}

}  // namespace dn
