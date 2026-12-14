// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SurfacePanels.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/CurveMath.h"
#include "core/Interrupt.h"
#include "core/Panelize.h"
#include "core/SplitIso.h"
#include "core/nodes/PanelShapes.h"

namespace dn {

namespace {

using dn::nodes::psl::bestPlane;
using dn::nodes::psl::flatten;
using dn::nodes::psl::planarity;

// Parameters dividing the surface's iso curve at `at` (the other direction) into `n` pieces of equal length.
std::vector<double> evenParameters(const ON_Surface& s, int dir, double at, int n)
{
    const ON_Interval d = s.Domain(dir);
    std::vector<double> t(size_t(n + 1));
    // (IsoCurve(dir, c): the curve along direction dir, the other parameter held at c.)
    std::unique_ptr<ON_Curve> iso(s.IsoCurve(dir, at));
    std::vector<double> lengths;
    const double total = iso ? arcLength(*iso, iso->Domain().Min(), iso->Domain().Max()) : 0;
    for (int i = 0; i <= n; ++i) lengths.push_back(total * i / n);
    const std::vector<double> ts = iso && total > 0 ? parametersAtLengths(*iso, lengths) : std::vector<double>{};
    for (int i = 0; i <= n; ++i) t[size_t(i)] = ts.size() == size_t(n + 1) ? ts[size_t(i)] : d.ParameterAt(double(i) / n);
    t.front() = d.Min(), t.back() = d.Max();
    return t;
}

// The iso curves' lengths along `dir` at the start, middle and end of the other direction: least, middle, most.
void isoLengths(const ON_Surface& s, int dir, double& least, double& middle, double& most)
{
    const ON_Interval o = s.Domain(1 - dir);
    least = 1e300, most = 0, middle = 0;
    for (double f : {0.0, 0.5, 1.0}) {
        double len = 0;
        std::unique_ptr<ON_Curve> iso(s.IsoCurve(dir, o.ParameterAt(f)));
        if (iso) len = arcLength(*iso, iso->Domain().Min(), iso->Domain().Max());
        least = std::min(least, len), most = std::max(most, len);
        if (f == 0.5) middle = len;
    }
    if (least > most) least = most;
}

// The flat polygon `pts` (in `plane`) with every side moved in by `d`. Empty when it would turn inside out.
std::vector<ON_3dPoint> inset(const std::vector<ON_3dPoint>& pts, const ON_Plane& plane, double d)
{
    const size_t n = pts.size();
    if (d <= 0) return pts;
    std::vector<ON_2dPoint> q(n);
    for (size_t i = 0; i < n; ++i) {
        const ON_3dVector v = pts[i] - plane.origin;
        q[i] = ON_2dPoint(v * plane.xaxis, v * plane.yaxis);
    }
    double a = 0;
    for (size_t i = 0; i < n; ++i) a += q[i].x * q[(i + 1) % n].y - q[(i + 1) % n].x * q[i].y;
    const double sign = a >= 0 ? 1 : -1;  // anticlockwise: inward is to the left
    std::vector<ON_2dPoint> out(n);
    for (size_t i = 0; i < n; ++i) {
        const ON_2dPoint& p0 = q[(i + n - 1) % n];
        const ON_2dPoint& p1 = q[i];
        const ON_2dPoint& p2 = q[(i + 1) % n];
        ON_2dVector e1 = p1 - p0, e2 = p2 - p1;
        if (!e1.Unitize() || !e2.Unitize()) return {};
        const ON_2dVector n1(-e1.y * sign, e1.x * sign), n2(-e2.y * sign, e2.x * sign);
        // The corner moves along the bisector of the two inward normals, far enough that both sides move d.
        ON_2dVector b = n1 + n2;
        if (!b.Unitize()) return {};
        const double c = b * n1;
        if (c < 1e-6) return {};
        out[i] = p1 + (d / c) * b;
    }
    double a2 = 0;
    for (size_t i = 0; i < n; ++i) a2 += out[i].x * out[(i + 1) % n].y - out[(i + 1) % n].x * out[i].y;
    if (a2 * a <= 0 || std::abs(a2) >= std::abs(a)) return {};
    std::vector<ON_3dPoint> r(n);
    for (size_t i = 0; i < n; ++i) r[i] = plane.origin + out[i].x * plane.xaxis + out[i].y * plane.yaxis;
    return r;
}

std::unique_ptr<ON_Brep> flatPanel(const ON_Plane& plane, const std::vector<ON_3dPoint>& outline)
{
    ON_3dPointArray arr;
    for (const ON_3dPoint& p : outline) arr.Append(p);
    arr.Append(outline.front());
    ON_PolylineCurve c(arr);
    std::unique_ptr<ON_Brep> b(ON_BrepTrimmedPlane(plane, c));
    if (b && !b->IsValid()) b.reset();
    return b;
}

double polygonArea(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector s(0, 0, 0);
    for (size_t i = 0; i < p.size(); ++i) s += ON_CrossProduct(p[i] - p[0], p[(i + 1) % p.size()] - p[0]);
    return 0.5 * s.Length();
}

// What a panel's shape is told by: its sides and (quads) diagonals, each group sorted; curved quads also their warp.
std::vector<double> shapeKey(const PanelInfo& p, bool curved)
{
    std::vector<double> sides, diag, key;
    const size_t n = p.corners.size();
    for (size_t i = 0; i < n; ++i) sides.push_back(p.corners[i].DistanceTo(p.corners[(i + 1) % n]));
    if (n == 4) diag = {p.corners[0].DistanceTo(p.corners[2]), p.corners[1].DistanceTo(p.corners[3])};
    std::sort(sides.begin(), sides.end());
    std::sort(diag.begin(), diag.end());
    key = sides;
    key.insert(key.end(), diag.begin(), diag.end());
    if (curved) key.push_back(p.warp);
    return key;
}

std::string num(double v)
{
    char b[48];
    const double a = std::abs(v);
    std::snprintf(b, sizeof b, a >= 100 || a == 0 ? "%.0f" : a >= 1 ? "%.2f" : "%.4f", v);
    std::string s = b;
    if (s.find('.') != std::string::npos) {
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    return s;
}

}  // namespace

const char* panelModeName(PanelMode m)
{
    return m == PanelMode::PlanarQuad ? "PlanarQuad" : m == PanelMode::Triangle ? "Triangle" : "Quad";
}

void smallestRectangle(const std::vector<ON_3dPoint>& pts, const ON_Plane& plane, double& width, double& height)
{
    width = height = 0;
    if (pts.size() < 2) return;
    std::vector<ON_2dPoint> q;
    for (const ON_3dPoint& p : pts) {
        const ON_3dVector v = p - plane.origin;
        q.emplace_back(v * plane.xaxis, v * plane.yaxis);
    }
    double best = 1e300;
    // The smallest rectangle has a side along one of the hull's sides; the panels are small polygons, so every side
    // of the polygon is tried.
    for (size_t i = 0; i < q.size(); ++i) {
        ON_2dVector e = q[(i + 1) % q.size()] - q[i];
        if (!e.Unitize()) continue;
        const ON_2dVector f(-e.y, e.x);
        double a0 = 1e300, a1 = -1e300, b0 = 1e300, b1 = -1e300;
        for (const ON_2dPoint& p : q) {
            const ON_2dVector v(p.x, p.y);
            a0 = std::min(a0, v * e), a1 = std::max(a1, v * e), b0 = std::min(b0, v * f), b1 = std::max(b1, v * f);
        }
        const double w = a1 - a0, h = b1 - b0;
        if (w * h < best) best = w * h, width = std::max(w, h), height = std::min(w, h);
    }
}

PanelizeResult panelize(const ON_BrepFace& face, const PanelizeOptions& o, double tol)
{
    PanelizeResult r;
    const ON_Surface* s = face.SurfaceOf();
    if (!s) {
        r.error = "The face has no surface.";
        return r;
    }
    if (o.gap < 0 || o.size < 0 || o.minSize < 0 || o.maxSize < 0 || (o.maxSize > 0 && o.minSize > o.maxSize)) {
        r.error = "Gap and the sizes must not be negative, and MinSize no more than MaxSize.";
        return r;
    }
    double uLeast, uMid, uMost, vLeast, vMid, vMost;
    isoLengths(*s, 0, uLeast, uMid, uMost);
    isoLengths(*s, 1, vLeast, vMid, vMost);
    auto count = [&](int given, double least, double mid, double most) {
        if (given > 0) return given;
        int n = 8;
        if (o.size > 0) n = std::max(1, int(std::lround(mid / o.size)));
        else if (o.maxSize > 0 && o.minSize > 0) n = std::max(1, int(std::lround(mid / (0.5 * (o.minSize + o.maxSize)))));
        else if (o.maxSize > 0) n = std::max(1, int(std::ceil(most / o.maxSize - 1e-9)));
        else if (o.minSize > 0) n = std::max(1, int(std::floor(least / o.minSize + 1e-9)));
        // Within the range where the surface is longest and shortest, when it can be.
        if (o.maxSize > 0) n = std::max(n, int(std::ceil(most / o.maxSize - 1e-9)));
        if (o.minSize > 0)
            while (n > 1 && least / n < o.minSize && most / (n - 1) <= (o.maxSize > 0 ? o.maxSize : 1e300)) --n;
        return n;
    };
    r.uCount = count(o.uCount, uLeast, uMid, uMost);
    r.vCount = count(o.vCount, vLeast, vMid, vMost);
    const long long cells = (long long)r.uCount * r.vCount * (o.mode == PanelMode::Triangle ? 2 : 1);
    if (r.uCount > 2000 || r.vCount > 2000 || cells > o.maxPanels) {
        r.error = "That makes " + std::to_string(cells) + " panels, more than " + std::to_string(o.maxPanels) +
                  ": give larger panels (Size, MaxSize) or fewer cells.";
        return r;
    }
    const std::vector<double> us = evenParameters(*s, 0, s->Domain(1).Mid(), r.uCount);
    const std::vector<double> vs = evenParameters(*s, 1, s->Domain(0).Mid(), r.vCount);
    bool trimmed = face.LoopCount() > 1;
    if (const ON_BrepLoop* outer = face.OuterLoop())
        for (int i = 0; i < outer->TrimCount() && !trimmed; ++i)
            if (const ON_BrepTrim* t = outer->Trim(i)) trimmed = t->m_iso == ON_Surface::not_iso;
    int outside = 0;
    auto pt = [&](double u, double v) { return s->PointAt(u, v); };
    const bool flat = o.mode != PanelMode::Quad;
    auto kept = [&](int i, int j) { return !trimmed || insideTrims(face, 0.5 * (us[size_t(i)] + us[size_t(i + 1)]), 0.5 * (vs[size_t(j)] + vs[size_t(j + 1)])); };
    // Planar quads: the grid's corners moved (each along its normal, as little as will do) so every quad is flat and
    // neighbours still share their corners (core/Panelize.h's planarizePanels): panels that meet edge to edge. When that
    // cannot be done (too many panels to solve at once, or the surface bends too much both ways), each panel is made
    // flat on its own instead (said in the notes: their edges then do not quite meet).
    const int stride = r.vCount + 1;
    std::vector<ON_3dPoint> shared;
    std::vector<double> sharedMove;
    if (o.mode == PanelMode::PlanarQuad) {
        PanelMesh m;
        for (int i = 0; i <= r.uCount; ++i)
            for (int j = 0; j <= r.vCount; ++j) m.points.push_back(pt(us[size_t(i)], vs[size_t(j)]));
        for (int i = 0; i < r.uCount; ++i)
            for (int j = 0; j < r.vCount; ++j)
                if (kept(i, j)) m.faces.push_back({i * stride + j, (i + 1) * stride + j, (i + 1) * stride + j + 1, i * stride + j + 1});
        // The cells' own warp first: what moving the corners has to undo.
        double warped = 0;
        for (const auto& f : m.faces) {
            const std::vector<ON_3dPoint> q = {m.points[size_t(f[0])], m.points[size_t(f[1])], m.points[size_t(f[2])], m.points[size_t(f[3])]};
            warped = std::max(warped, planarity(q, bestPlane(q)));
        }
        double move = 0;
        if (m.faces.size() <= 2500 && warped > tol) {
            const std::vector<ON_3dPoint> before = m.points;
            move = planarizePanels(m, tol);
            double worst = 0;
            for (const auto& f : m.faces) {
                const std::vector<ON_3dPoint> q = {m.points[size_t(f[0])], m.points[size_t(f[1])], m.points[size_t(f[2])], m.points[size_t(f[3])]};
                worst = std::max(worst, planarity(q, bestPlane(q)));
            }
            // Shared corners only while they stay near the surface: a surface twisted the same way all over (a little
            // warp in every cell) is flattened with shared corners only by bending the whole grid away from it (146 off
            // for 0.6 of warp on a 30 x 20 m roof); then each panel is flattened on its own, its edges off by its warp.
            if (worst <= 2 * tol && move <= std::max(4 * warped, 10 * tol)) {
                r.planarizeMove = move;
                shared = m.points;
                for (size_t k = 0; k < before.size(); ++k) sharedMove.push_back(before[k].DistanceTo(shared[k]));
                r.sharedCorners = true;
            }
        }
        if (warped <= tol) {
            r.sharedCorners = true;  // flat already: the cells' own corners
            shared = m.points;
            sharedMove.assign(shared.size(), 0.0);
        }
        if (!r.sharedCorners) {
            std::string why = m.faces.size() > 2500 ? "more than 2500 panels to solve at once"
                            : "that would move corners up to " + num(move) + " off the surface, for a warp of " + num(warped);
            r.notes.push_back("Flat quads with shared corners were not used (" + why + "): each panel is flattened on its own, so neighbouring edges differ by up to its warp (taken up in the joint).");
        }
    }
    for (int i = 0; i < r.uCount; ++i)
        for (int j = 0; j < r.vCount; ++j) {
            if (interrupted()) {
                r.error = "Stopped.";
                return r;
            }
            const double u0 = us[size_t(i)], u1 = us[size_t(i + 1)], v0 = vs[size_t(j)], v1 = vs[size_t(j + 1)];
            const double um = 0.5 * (u0 + u1), vm = 0.5 * (v0 + v1);
            if (!kept(i, j)) {
                ++outside;
                continue;
            }
            const std::vector<ON_3dPoint> quad = {pt(u0, v0), pt(u1, v0), pt(u1, v1), pt(u0, v1)};
            std::vector<std::vector<ON_3dPoint>> pieces;
            if (o.mode == PanelMode::Triangle) pieces = {{quad[0], quad[1], quad[2]}, {quad[0], quad[2], quad[3]}};
            else pieces = {quad};
            for (const auto& corners : pieces) {
                PanelInfo p;
                p.corners = corners;
                p.row = i, p.column = j;
                const ON_Plane plane = bestPlane(corners);
                p.warp = corners.size() == 4 ? planarity(corners, plane) : 0;
                p.minSide = 1e300;
                for (size_t k = 0; k < corners.size(); ++k) {
                    const double side = corners[k].DistanceTo(corners[(k + 1) % corners.size()]);
                    p.minSide = std::min(p.minSide, side), p.maxSide = std::max(p.maxSide, side);
                }
                std::unique_ptr<ON_Brep> b;
                std::vector<ON_3dPoint> cut;
                ON_Plane cutPlane = plane;
                if (flat) {
                    ON_Plane fit = plane;
                    std::vector<ON_3dPoint> onPlane;
                    double cornerMove = p.warp;
                    if (r.sharedCorners) {
                        const int at[4] = {i * stride + j, (i + 1) * stride + j, (i + 1) * stride + j + 1, i * stride + j + 1};
                        std::vector<ON_3dPoint> moved;
                        cornerMove = 0;
                        for (int k : at) moved.push_back(shared[size_t(k)]), cornerMove = std::max(cornerMove, sharedMove[size_t(k)]);
                        fit = bestPlane(moved);
                        onPlane = flatten(moved, fit);
                    } else {
                        onPlane = flatten(corners, plane);
                    }
                    p.area = polygonArea(onPlane);
                    // How far the flat panel sits off the surface: at its corners, and where the surface bulges in
                    // the middle of the cell.
                    // (A triangle's middle: its corners' parameters averaged.)
                    ON_3dPoint mid = pt(um, vm);
                    if (corners.size() == 3)
                        mid = &corners == &pieces[0] ? pt((u0 + u1 + u1) / 3, (v0 + v0 + v1) / 3) : pt((u0 + u1 + u0) / 3, (v0 + v1 + v1) / 3);
                    p.offSurface = std::max(cornerMove, std::abs(fit.DistanceTo(mid)));
                    cut = inset(onPlane, fit, 0.5 * o.gap);
                    if (cut.empty()) {
                        r.error = "The gap is too wide for panels this small.";
                        return r;
                    }
                    b = flatPanel(fit, cut);
                    cutPlane = fit;
                } else {
                    p.area = polygonArea({corners[0], corners[1], corners[2]}) + polygonArea({corners[0], corners[2], corners[3]});
                    // The surface's own patch, moved in from its neighbours by half the joint.
                    double du = 0, dv = 0;
                    if (o.gap > 0) {
                        ON_3dPoint at;
                        ON_3dVector su, sv;
                        s->Ev1Der(um, vm, at, su, sv);
                        if (su.Length() > 0) du = 0.5 * o.gap / su.Length();
                        if (sv.Length() > 0) dv = 0.5 * o.gap / sv.Length();
                        if (2 * du >= u1 - u0 || 2 * dv >= v1 - v0) {
                            r.error = "The gap is too wide for panels this small.";
                            return r;
                        }
                    }
                    std::unique_ptr<ON_Surface> patch(s->DuplicateSurface());
                    if (patch && patch->Trim(0, ON_Interval(u0 + du, u1 - du)) && patch->Trim(1, ON_Interval(v0 + dv, v1 - dv))) {
                        b = std::make_unique<ON_Brep>();
                        ON_Surface* raw = patch.release();
                        if (!b->Create(raw)) {
                            delete raw;
                            b.reset();
                        } else if (face.m_bRev) {
                            b->Flip();
                        }
                    }
                    cut = flatten({pt(u0 + du, v0 + dv), pt(u1 - du, v0 + dv), pt(u1 - du, v1 - dv), pt(u0 + du, v1 - dv)}, plane);
                }
                if (!b) {
                    r.error = "A panel could not be made.";
                    return r;
                }
                smallestRectangle(cut, cutPlane, p.cutWidth, p.cutHeight);
                r.panels.push_back(std::move(p));
                r.breps.push_back(std::move(b));
            }
        }
    if (r.panels.empty()) {
        r.error = "No panels: the face's trims leave no whole cell.";
        return r;
    }
    if (trimmed) r.notes.push_back("The face is trimmed: " + std::to_string(outside) + " cells outside it were left out (cells are kept or left whole, not cut at the trim).");
    // The numbers.
    double sumSide = 0, sumWarp = 0;
    r.minSide = r.minArea = r.minCut[0] = r.minCut[1] = 1e300;
    for (const PanelInfo& p : r.panels) {
        r.minSide = std::min(r.minSide, p.minSide), r.maxSide = std::max(r.maxSide, p.maxSide);
        r.minArea = std::min(r.minArea, p.area), r.maxArea = std::max(r.maxArea, p.area);
        r.maxWarp = std::max(r.maxWarp, p.warp);
        r.maxOffSurface = std::max(r.maxOffSurface, p.offSurface);
        r.minCut[0] = std::min(r.minCut[0], p.cutWidth), r.maxCut[0] = std::max(r.maxCut[0], p.cutWidth);
        r.minCut[1] = std::min(r.minCut[1], p.cutHeight), r.maxCut[1] = std::max(r.maxCut[1], p.cutHeight);
        sumSide += 0.5 * (p.minSide + p.maxSide);
        sumWarp += p.warp;
    }
    r.meanWarp = sumWarp / double(r.panels.size());
    const double meanSide = sumSide / double(r.panels.size());
    r.typeTolerance = o.typeTolerance > 0 ? o.typeTolerance : std::max(10 * tol, 0.001 * meanSide);
    // Types: each panel is the first earlier type within the tolerance in every number (bucketed by perimeter).
    std::map<long long, std::vector<int>> buckets;  // perimeter bucket -> types
    std::vector<std::vector<double>> reps;
    const double t = r.typeTolerance;
    for (PanelInfo& p : r.panels) {
        const std::vector<double> key = shapeKey(p, !flat);
        double per = 0;
        for (size_t k = 0; k < p.corners.size(); ++k) per += key[k];
        const long long bucket = (long long)std::floor(per / t);
        int found = -1;
        for (long long b = bucket - 6; b <= bucket + 6 && found < 0; ++b) {
            auto it = buckets.find(b);
            if (it == buckets.end()) continue;
            for (int ty : it->second) {
                bool same = reps[size_t(ty)].size() == key.size();
                for (size_t k = 0; same && k < key.size(); ++k) same = std::abs(reps[size_t(ty)][k] - key[k]) <= t;
                if (same) {
                    found = ty;
                    break;
                }
            }
        }
        if (found < 0) {
            found = int(reps.size());
            reps.push_back(key);
            buckets[bucket].push_back(found);
        }
        p.type = found;
    }
    r.types = int(reps.size());
    // (Triangles: their diagonal is longer by design; the range is the cells' sides.)
    if ((o.minSize > 0 || o.maxSize > 0) && o.mode != PanelMode::Triangle) {
        int under = 0, over = 0;
        for (const PanelInfo& p : r.panels) {
            if (o.minSize > 0 && p.minSide < o.minSize - tol) ++under;
            if (o.maxSize > 0 && p.maxSide > o.maxSize + tol) ++over;
        }
        if (under || over)
            r.notes.push_back(std::to_string(under) + " panels have a side under MinSize and " + std::to_string(over) +
                              " a side over MaxSize: the surface's length changes too much across it for one grid (give UCount / VCount, or a wider range).");
    }
    return r;
}

std::vector<std::string> panelizeSummary(const PanelizeResult& r, const std::string& unit)
{
    std::vector<std::string> out;
    const std::string u = unit.empty() ? "" : " " + unit;
    const char* kind = r.panels.empty() || r.panels[0].corners.size() == 4 ? "quads" : "triangles";
    out.push_back("panels: " + std::to_string(r.panels.size()) + " " + kind + " (" + std::to_string(r.uCount) + " x " + std::to_string(r.vCount) + " cells)");
    out.push_back("sides: " + num(r.minSide) + " to " + num(r.maxSide) + u);
    out.push_back("areas: " + num(r.minArea) + " to " + num(r.maxArea) + (u.empty() ? "" : u + "²"));
    out.push_back("warp: max " + num(r.maxWarp) + u + ", mean " + num(r.meanWarp) + u + " (corner farthest from the panel's best plane)");
    if (r.sharedCorners) out.push_back("flat quads with shared corners: corners moved at most " + num(r.planarizeMove) + u + " off the surface");
    if (r.maxOffSurface > 0) out.push_back("flat panels off the surface: max " + num(r.maxOffSurface) + u);
    out.push_back("cut sizes (flat, with the joint): " + num(r.minCut[0]) + " x " + num(r.minCut[1]) + " to " + num(r.maxCut[0]) + " x " + num(r.maxCut[1]) + u);
    out.push_back("types: " + std::to_string(r.types) + " (panels the same within " + num(r.typeTolerance) + u + ")");
    return out;
}

}  // namespace dn
