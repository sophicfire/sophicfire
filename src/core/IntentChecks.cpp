// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35L-B (docs/commands/ai_modeling_logic.md): the intents' checks before they act (see IntentChecks.h).
#include "core/IntentChecks.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <map>
#include <set>

#include "core/CurveMath.h"
#include "core/HardSurface.h"
#include "core/Hole.h"
#include "core/Interrupt.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}

std::string pt(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }

double sizeOf(const ON_Brep& b)
{
    const ON_BoundingBox box = b.BoundingBox();
    return box.IsValid() ? std::max(box.Diagonal().Length(), 1e-6) : 1.0;
}

ON_3dVector unit(ON_3dVector v) { return v.Unitize() ? v : ON_3dVector::ZeroVector; }

// The faces on an edge's two sides.
std::vector<int> facesOfEdge(const ON_Brep& b, int e)
{
    std::vector<int> out;
    const ON_BrepEdge& E = b.m_E[e];
    for (int k = 0; k < E.m_ti.Count(); ++k) {
        const ON_BrepTrim& t = b.m_T[E.m_ti[k]];
        if (t.m_li >= 0) out.push_back(b.m_L[t.m_li].m_fi);
    }
    return out;
}

// Whether the outline point q lies on the solid's surface (on face `face`'s side): a short ray down onto it hits there.
bool onSurface(const ON_Brep& b, const ON_3dPoint& q, const ON_3dVector& out, double step)
{
    const double d = rayToBrep(b, q + step * out, -out, 4 * step);
    return d >= 0 && d <= 2.5 * step;
}

}  // namespace

double thicknessUnder(const ON_Brep& b, int face, const ON_3dPoint& p)
{
    if (face < 0 || face >= b.m_F.Count()) return -1;
    const ON_3dVector in = unit(inwardAt(b, face, p));
    if (in.IsZero()) return -1;
    const double size = sizeOf(b), step = 1e-4 * size;
    const double d = rayToBrep(b, p + step * in, in, 2 * size);
    return d < 0 ? -1 : d + step;
}

double workableBelow(double limit)
{
    if (!(limit > 0)) return 0;
    const double v = 0.9 * limit;
    const double mag = std::pow(10.0, std::floor(std::log10(v)) - 1);  // two figures
    return std::floor(v / mag) * mag;
}

std::string checkEdgeRounding(const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer)
{
    return edgeRoundingRefusal(edgeRoundingLimits(b, edges), size, chamfer);
}

std::vector<EdgeRoundingLimit> edgeRoundingLimits(const ON_Brep& b, const std::vector<int>& edges)
{
    std::vector<EdgeRoundingLimit> out;
    const double model = sizeOf(b), eps = 1e-3 * model;
    const auto ray = brepRays(b);
    std::map<int, ON_3dPoint> middleOf;  // each face's box middle, once
    const std::set<int> chosen(edges.begin(), edges.end());
    // A point near one of the chosen edges (the same rounding takes from there too; a circle's far side is the same edge).
    auto nearChosen = [&](const ON_3dPoint& h) {
        for (int e : chosen) {
            const ON_BrepEdge& E = b.m_E[e];
            if (E.BoundingBox().MinimumDistanceTo(h) > 3 * eps) continue;
            if (E.PointAt(closestParameter(E, h)).DistanceTo(h) <= 3 * eps) return true;
        }
        return false;
    };
    // Whether a point lies on a face, clear of its outline (its seam is none; nor is edge `from` right beside the point `m`
    // the ray set out from: a tightly curved face is left that soon).
    auto withinFace = [&](int f, const ON_3dPoint& h, int from, const ON_3dPoint& m) {
        double u = 0, v = 0;
        if (nearestOnSurface(*b.m_F[f].SurfaceOf(), h, u, v) > eps || !insideTrims(b.m_F[f], u, v)) return false;
        for (int li = 0; li < b.m_F[f].m_li.Count(); ++li) {
            const ON_BrepLoop& L = b.m_L[b.m_F[f].m_li[li]];
            for (int ti = 0; ti < L.m_ti.Count(); ++ti) {
                const ON_BrepTrim& t = b.m_T[L.m_ti[ti]];
                if (t.m_ei < 0 || t.m_type == ON_BrepTrim::seam) continue;
                if (t.m_ei == from && h.DistanceTo(m) < 8 * eps) continue;
                const ON_BrepEdge& E = b.m_E[t.m_ei];
                if (E.PointAt(closestParameter(E, h)).DistanceTo(h) <= 3 * eps) return false;
            }
        }
        return true;
    };
    for (int e : edges) {
        if (interrupted()) break;  // a time limit: the caller throws the result away
        out.push_back({e, 1e300, {}});
        double& worstLimit = out.back().limit;
        std::string& worstWhy = out.back().why;
        if (e < 0 || e >= b.m_E.Count()) continue;
        const std::vector<int> fs = facesOfEdge(b, e);
        if (fs.size() != 2 || fs[0] == fs[1]) continue;
        const ON_BrepEdge& E = b.m_E[e];
        const ON_3dPoint m = E.PointAt(E.Domain().Mid());
        const ON_3dVector T = unit(E.TangentAt(E.Domain().Mid()));
        if (T.IsZero()) continue;
        for (int side = 0; side < 2; ++side) {
            const int F = fs[size_t(side)], G = fs[size_t(1 - side)];  // F: the face whose width is measured, from G
            const ON_3dVector nG = unit(-inwardAt(b, G, m)), nF = unit(-inwardAt(b, F, m));
            if (nG.IsZero() || nF.IsZero()) continue;
            // Into each face from the edge, square to it.
            auto into = [&](const ON_3dVector& n, int face) {
                ON_3dVector d = unit(ON_CrossProduct(n, T));
                // Card 77L (A2): which way is told by the face itself (a bulging face runs away from its box's middle first).
                if (!b.m_F[face].IsPlanar(nullptr, 1e-6 * model)) {
                    auto on = [&](double side) {
                        double u = 0, v = 0;
                        const double off = nearestOnSurface(*b.m_F[face].SurfaceOf(), m + 2 * side * eps * d, u, v);
                        return off < eps && insideTrims(b.m_F[face], u, v);
                    };
                    const bool ahead = on(1), behind = on(-1);
                    if (ahead != behind) return ahead ? d : -d;
                }
                auto it = middleOf.find(face);
                if (it == middleOf.end()) {
                    std::unique_ptr<ON_Brep> one(b.DuplicateFace(face, false));
                    it = middleOf.emplace(face, one ? one->BoundingBox().Center() : m).first;
                }
                const ON_3dPoint c = it->second;
                if ((c - m) * d < 0) d = -d;
                return d;
            };
            const ON_3dVector tF = into(nF, F), tG = into(nG, G);
            if (tF * nG >= -0.05) continue;  // not a convex edge (a concave one adds material): no limit here
            const ON_3dPoint q = m + eps * tG;
            ON_3dPoint from = q - eps * nG;
            double d = ray(from, -nG, 2 * model);
            // Card 77L (A2): beside a curved face the start can still be a hair outside the mesh looked at: the first thing
            // met is then the way in, and the ray goes on.
            if (d >= 0 && d < 8 * eps && !b.m_F[G].IsPlanar(nullptr, 1e-6 * model)) {
                const ON_3dPoint in = from - d * nG;
                double u = 0, v = 0;
                if (nearestOnSurface(*b.m_F[G].SurfaceOf(), in, u, v) < eps && inwardAt(b, G, in) * -nG > 0) {
                    from = in - 0.1 * eps * nG;
                    d = ray(from, -nG, 2 * model);
                }
            }
            if (d < 0) continue;
            const ON_3dPoint hit = from - d * nG;
            const double width = hit.DistanceTo(q);
            const bool bothEnds = nearChosen(hit);
            // Card 77L (A2): over a face bending away (a sphere round a bored hole, a cylinder crossed by another) the ray
            // comes out through that face itself a hair further on: that says nothing about how wide it is.
            if (b.m_F[F].SurfaceOf() && !b.m_F[F].IsPlanar(nullptr, 1e-6 * model) && withinFace(F, hit, e, m)) continue;
            const double limit = bothEnds ? 0.5 * width : width;
            if (limit < worstLimit) {
                worstLimit = limit;
                worstWhy = "face " + std::to_string(F) + " beside edge " + std::to_string(e) + " is only " + num(width) + " across (from " + pt(m) +
                           ")" + (bothEnds ? " and is rounded from both sides, so each rounding gets half of it" : "");
            }
        }
    }
    return out;
}

std::string edgeRoundingRefusal(const std::vector<EdgeRoundingLimit>& limits, double size, bool chamfer)
{
    double worstLimit = 1e300;
    std::string worstWhy;
    for (const EdgeRoundingLimit& l : limits)
        if (l.limit < worstLimit) worstLimit = l.limit, worstWhy = l.why;
    if (worstLimit >= 1e299 || size < worstLimit * (1 - 1e-6)) return {};
    const char* what = chamfer ? "a chamfer of " : "a fillet of radius ";
    return std::string(what) + num(size) + " does not fit: " + worstWhy + ". Give " + (chamfer ? "distance" : "radius") +
           " less than " + num(worstLimit) + " (e.g. " + num(workableBelow(worstLimit)) + "), or round fewer edges.";
}

std::string checkFootprint(const ON_Brep& b, int face, const ON_Plane& frame, bool round, double width, double length, const std::string& what)
{
    if (face < 0 || face >= b.m_F.Count()) return {};
    const ON_Surface* s = b.m_F[face].SurfaceOf();
    ON_Plane pl;
    const double model = sizeOf(b);
    if (!s || !s->IsPlanar(&pl, 1e-6 * model)) return {};  // curved faces: not judged
    const double step = 1e-4 * model;
    auto outline = [&](double scale) {
        std::vector<ON_3dPoint> pts;
        if (round) {
            const double r = 0.5 * width * scale;
            for (int k = 0; k < 24; ++k) {
                const double a = 2 * ON_PI * k / 24;
                pts.push_back(frame.origin + r * std::cos(a) * frame.xaxis + r * std::sin(a) * frame.yaxis);
            }
        } else {
            const double w = 0.5 * width * scale, l = 0.5 * length * scale;
            for (int k = 0; k <= 8; ++k) {
                const double t = -1 + 2.0 * k / 8;
                for (const ON_3dPoint& p : {frame.origin + t * w * frame.xaxis - l * frame.yaxis, frame.origin + t * w * frame.xaxis + l * frame.yaxis,
                                            frame.origin - w * frame.xaxis + t * l * frame.yaxis, frame.origin + w * frame.xaxis + t * l * frame.yaxis})
                    pts.push_back(p);
            }
        }
        return pts;
    };
    auto fits = [&](double scale, ON_3dPoint* off) {
        for (const ON_3dPoint& q : outline(scale))
            if (!onSurface(b, q, frame.zaxis, step)) {
                if (off) *off = q;
                return false;
            }
        return true;
    };
    ON_3dPoint off;
    if (fits(1, &off)) return {};
    if (!onSurface(b, frame.origin, frame.zaxis, step)) return {};  // its middle is not on the face: not for this check to say
    double lo = 0, hi = 1;
    for (int i = 0; i < 20; ++i) {
        const double mid = 0.5 * (lo + hi);
        (fits(mid, nullptr) ? lo : hi) = mid;
    }
    const std::string size = round ? "diameter " + num(width) : num(width) + " x " + num(length);
    const std::string room = round ? "diameter less than " + num(lo * width) + " (e.g. " + num(workableBelow(lo * width)) + ")"
                                   : "size less than " + num(lo * width) + " x " + num(lo * length) + " (e.g. " + num(workableBelow(lo * width)) +
                                         " x " + num(workableBelow(lo * length)) + ")";
    return what + " (" + size + ") does not fit on face " + std::to_string(face) + " there: its edge runs off the face at " +
           pt(off) + ". Give " + room + ", or move it (at= / offset=) further from the face's edge.";
}

std::string checkDepth(const ON_Brep& b, int face, const ON_3dPoint& p, double depth, const std::string& what, const std::string& through)
{
    const double t = thicknessUnder(b, face, p);
    if (t <= 0 || depth < t * (1 - 1e-6)) return {};
    return "the solid is only " + num(t) + " thick under face " + std::to_string(face) + " there, so " + what + " " + num(depth) +
           " deep breaks out the other side. Give depth less than " + num(t) + " (e.g. " + num(workableBelow(t)) + ")" +
           (through.empty() ? "" : ", or " + through) + ".";
}

std::string checkShell(double thickness, double thinnest, const ON_3dPoint& at, bool open)
{
    // Closed, the wall comes in from both sides of the thinnest part; open, it may come from one side only.
    const double limit = open ? thinnest : 0.5 * thinnest;
    if (!(thinnest > 0) || thickness < limit * (1 - 1e-6)) return {};
    return "the solid's thinnest part is " + num(thinnest) + " across (at " + pt(at) + "): a shell wall of " + num(thickness) +
           (open ? " leaves nothing there" : " from both sides leaves nothing there") + ". Give thickness less than " + num(limit) +
           " (e.g. " + num(workableBelow(limit)) + ").";
}

}  // namespace dn
