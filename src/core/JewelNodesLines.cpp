// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-1: rope and beads along a curve, and a straight design flowed onto a ring, a bangle, a Moebius band, a
// curve's band or a surface. See core/JewelNodes.h. (The chain is in core/JewelChain.cpp since card 66F.)
#include <algorithm>
#include <cmath>

#include "core/CountLimit.h"
#include "core/CurveMath.h"
#include "core/Deform.h"
#include "core/JewelNodes.h"
#include "core/ScaleDecor.h"

namespace dn::jewelnodes {

namespace {

ON_2dPoint P2(double x, double y) { return ON_2dPoint(x, y); }

std::unique_ptr<ON_Brep> ball(const ON_3dPoint& c, double r)
{
    if (!(r > 0)) return nullptr;
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(c, r)));
    if (b && b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return b;
}

// Lengths along: n spans (closed: n points, the start not repeated).
std::vector<double> stations(double L, bool closed, int n)
{
    std::vector<double> s;
    for (int i = 0; i < (closed ? n : n + 1); ++i) s.push_back(L * i / n);
    return s;
}

}  // namespace

// ---------------------------------------------------------------- rope

const std::vector<std::string>& ropeKindNames()
{
    static const std::vector<std::string> n{"Plain", "Square", "Trapezoid", "Graded", "Double"};
    return n;
}
std::optional<RopeKind> ropeKindNamed(const std::string& text)
{
    const int i = namedIndex(text, ropeKindNames());
    if (i < 0) return std::nullopt;
    return RopeKind(i);
}

RopeResult rope(const ON_Curve& path, const RopeSet& s, const ON_3dVector* up)
{
    RopeResult out;
    const CurveFrames frames(path, up);
    if (!frames.ok()) return out.why = "The curve has no length.", std::move(out);
    if (!(s.size > 0)) return out.why = "The size must be above 0.", std::move(out);
    const double L = frames.length();
    const bool closed = frames.closed();
    double lay = s.lay > 0 ? s.lay : 3.4 * s.size;
    // Card 58G: a millimetre rope along metres (the scale's size in a metre model) is refused, not run out of memory.
    if (std::string many = tooMany(L / lay, "turns of the rope", 2000); !many.empty()) return out.why = many, std::move(out);
    const int turns = std::max(1, int(std::lround(L / lay)));
    if (closed) lay = L / turns;
    out.turns = closed ? turns : int(std::ceil(L / lay));
    const double hand = s.left ? -1 : 1;
    const int n = std::max(24, int(std::ceil(L / lay * 16)));
    const auto at = stations(L, closed, n);
    const auto sizeAt = s.kind == RopeKind::Graded ? gradedSize(s.size, s.sizeTo > 0 ? s.sizeTo : 0.5 * s.size, closed)
                                                   : std::function<double(double)>([&](double) { return s.size; });
    // Round strands twisted round the curve, `across` to one side (Double: two ropes), the other hand when `flip`.
    auto strands = [&](double size0, double across, bool flip, const std::function<double(double)>& sz) {
        const int k = std::clamp(s.strands, 2, 6);
        for (int j = 0; j < k; ++j) {
            std::vector<ON_3dPoint> pts;
            std::vector<double> radii;
            for (double len : at) {
                const double d = sz ? sz(len / L) : size0;
                const double r = d / 4, a = r;
                const double th = (flip ? -hand : hand) * 2 * ON_PI * len / lay + 2 * ON_PI * j / k;
                const ON_Plane f = frames.at(len);
                pts.push_back(f.origin + f.yaxis * (across + a * std::cos(th)) + f.zaxis * (a * std::sin(th)));
                radii.push_back(r);
            }
            if (auto b = tubeThrough(pts, radii, closed, s.tol)) out.parts.push_back(std::move(b));
            else if (out.why.empty()) out.why = "a strand could not be made";
        }
    };
    switch (s.kind) {
    case RopeKind::Plain: strands(s.size, 0, false, nullptr); break;
    case RopeKind::Graded: strands(s.size, 0, false, sizeAt); break;
    case RopeKind::Double:
        strands(s.size, -0.5 * s.size, false, nullptr);
        strands(s.size, 0.5 * s.size, true, nullptr);
        break;
    case RopeKind::Square:
    case RopeKind::Trapezoid: {
        // One bar of that section turned round its axis as it goes: twisted wire.
        std::vector<ON_2dPoint> sec;
        const double h = 0.5 * s.size;
        if (s.kind == RopeKind::Square) {
            const double e = h * std::sqrt(0.5) * 1.02;
            sec = {P2(-e, -e), P2(e, -e), P2(e, e), P2(-e, e)};
        } else {
            sec = {P2(-h, -0.35 * s.size), P2(h, -0.35 * s.size), P2(0.45 * h, 0.35 * s.size), P2(-0.45 * h, 0.35 * s.size)};
        }
        // A quarter (square) or a half turn (trapezoid) looks the same again: lay the facets that often.
        const double per = s.kind == RopeKind::Square ? 0.25 : 0.5;
        std::vector<std::vector<ON_3dPoint>> rows;
        for (double len : at) {
            const double th = hand * 2 * ON_PI * per * len / (lay * per);
            const ON_Plane f = frames.at(len);
            std::vector<ON_3dPoint> row;
            for (const auto& q : sec) {
                const double y = q.x * std::cos(th) - q.y * std::sin(th), z = q.x * std::sin(th) + q.y * std::cos(th);
                row.push_back(f.origin + f.yaxis * y + f.zaxis * z);
            }
            rows.push_back(std::move(row));
        }
        if (auto b = loftRows(rows, false, closed, s.tol)) out.parts.push_back(std::move(b));
        else out.why = "the twisted bar could not be made";
        break;
    }
    }
    if (out.parts.empty() && out.why.empty()) out.why = "nothing could be made";
    return out;
}

// ---------------------------------------------------------------- beads

const std::vector<std::string>& beadKindNames()
{
    static const std::vector<std::string> n{"Round", "Graded", "Faceted", "GradedFaceted"};
    return n;
}
std::optional<BeadKind> beadKindNamed(const std::string& text)
{
    const int i = namedIndex(text, beadKindNames());
    if (i < 0) return std::nullopt;
    return BeadKind(i);
}

std::unique_ptr<ON_Brep> facetedBead(const ON_Plane& f, double size, int facets)
{
    const double R = 0.5 * size;
    const int k = std::clamp(facets, 6, 48);
    // Rings at four latitudes round the axis (f's x), each turned half a facet from the last; tips at the axis.
    const double lat[] = {-55, -18, 18, 55};
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 4; ++i) {
        const double b = lat[i] * ON_PI / 180;
        for (int j = 0; j < k; ++j) {
            const double a = 2 * ON_PI * (j + 0.5 * (i % 2)) / k;
            pts.push_back(f.origin + f.xaxis * (R * std::sin(b)) + (f.yaxis * std::cos(a) + f.zaxis * std::sin(a)) * (R * std::cos(b)));
        }
    }
    const int s0 = int(pts.size());
    pts.push_back(f.origin - f.xaxis * (0.92 * R));
    pts.push_back(f.origin + f.xaxis * (0.92 * R));
    std::vector<std::vector<int>> faces;
    for (int j = 0; j < k; ++j) faces.push_back({s0, (j + 1) % k, j});
    for (int j = 0; j < k; ++j) faces.push_back({s0 + 1, 3 * k + j, 3 * k + (j + 1) % k});
    for (int i = 0; i < 3; ++i) {
        const int a = i * k, b = (i + 1) * k;
        for (int j = 0; j < k; ++j) {
            const int j1 = (j + 1) % k;
            if (i % 2 == 0) {  // ring i+1 is turned on by half a facet
                faces.push_back({a + j, a + j1, b + j});
                faces.push_back({a + j1, b + j1, b + j});
            } else {
                faces.push_back({a + j, b + j1, b + j});
                faces.push_back({a + j, a + j1, b + j1});
            }
        }
    }
    double vol = 0;
    for (const auto& fc : faces)
        vol += ON_3dVector(pts[size_t(fc[0])]) * ON_CrossProduct(ON_3dVector(pts[size_t(fc[1])]), ON_3dVector(pts[size_t(fc[2])]));
    if (vol < 0)
        for (auto& fc : faces) std::reverse(fc.begin(), fc.end());
    return polyhedronBrep(pts, faces, 1e-7 * (1 + f.origin.DistanceTo(ON_3dPoint::Origin)) + 1e-9 * size);
}

BeadResult beadsAlong(const ON_Curve& path, const BeadSet& s, const ON_3dVector* up)
{
    BeadResult out;
    const CurveFrames frames(path, up);
    if (!frames.ok()) return out.why = "The curve has no length.", std::move(out);
    if (!(s.size > 0)) return out.why = "The size must be above 0.", std::move(out);
    const bool graded = s.kind == BeadKind::Graded || s.kind == BeadKind::GradedFaceted;
    const bool faceted = s.kind == BeadKind::Faceted || s.kind == BeadKind::GradedFaceted;
    const auto sizeAt = graded ? gradedSize(s.size, s.sizeTo > 0 ? s.sizeTo : 0.5 * s.size, frames.closed())
                               : std::function<double(double)>([&](double) { return s.size; });
    // Card 58G: millimetre beads along metres are refused before the layout, not run out of memory.
    if (std::string many = tooMany(s.count > 0 ? double(s.count) : frames.length() / std::max(1e-12, std::min(s.size, s.sizeTo > 0 ? s.sizeTo : s.size) + std::max(0.0, s.gap)),
                                   "beads", 5000);
        !many.empty())
        return out.why = many, std::move(out);
    const Layout lay = layoutBySize(frames.length(), frames.closed(), sizeAt, s.gap, s.count);
    if (lay.at.empty()) return out.why = "Not even one bead fits.", std::move(out);
    for (size_t i = 0; i < lay.at.size(); ++i) {
        const ON_Plane f = frames.at(lay.at[i]);
        auto b = faceted ? facetedBead(f, lay.sizes[i], s.facets) : ball(f.origin, 0.5 * lay.sizes[i]);
        if (b) out.beads.push_back(std::move(b));
        out.centres.push_back(f.origin), out.sizes.push_back(lay.sizes[i]);
    }
    if (s.wire > 0) {
        const int n = std::max(32, int(lay.at.size()) * 6);
        std::vector<ON_3dPoint> pts;
        for (double len : stations(frames.length(), frames.closed(), n)) pts.push_back(frames.at(len).origin);
        out.wire = tubeThrough(pts, std::vector<double>(pts.size(), 0.5 * s.wire), frames.closed(), s.tol);
    }
    return out;
}

// ---------------------------------------------------------------- flow onto

const std::vector<std::string>& flowTargetNames()
{
    static const std::vector<std::string> n{"Ring", "Bangle", "Mobius", "Curve", "Surface"};
    return n;
}
std::optional<FlowTarget> flowTargetNamed(const std::string& text)
{
    if (text == "Moebius" || text == "moebius" || text == "Möbius") return FlowTarget::Mobius;
    const int i = namedIndex(text, flowTargetNames());
    if (i < 0) return std::nullopt;
    return FlowTarget(i);
}

FlowResult flowOnto(const std::vector<const ON_Geometry*>& design, const ON_Geometry* target, const FlowSet& s)
{
    FlowResult out;
    ON_BoundingBox box;
    for (const ON_Geometry* g : design) {
        ON_BoundingBox b;
        if (g && g->GetTightBoundingBox(b)) box.Union(b);
    }
    if (!box.IsValid()) return out.why = "Design: nothing to flow.", std::move(out);
    const double x0 = box.m_min.x, L = box.m_max.x - box.m_min.x, cy = 0.5 * (box.m_min.y + box.m_max.y), W = box.m_max.y - box.m_min.y;
    if (!(L > 0)) return out.why = "Design: it has no length along x.", std::move(out);
    const int layers = std::max(1, s.layers);
    const double grade = std::clamp(s.grade, 0.05, 1.0);
    auto gradeAt = [&](double u, bool closed) {
        if (grade >= 1) return 1.0;
        const double w = closed ? 0.5 - 0.5 * std::cos(2 * ON_PI * u) : std::sin(ON_PI * std::clamp(u, 0.0, 1.0));
        return grade + (1 - grade) * w;
    };
    auto layerShift = [&](int j) { return (j - 0.5 * (layers - 1)) * (W + s.layerGap); };
    auto add = [&](const ON_Geometry& g, const Morph& m) {
        Deformed d = deform(g, m, std::max(s.tol, 1e-9));
        if (d.geometry) out.geometry.push_back(std::move(d.geometry));
        else if (out.why.empty()) out.why = d.why.empty() ? "a part could not be flowed" : d.why;
    };
    if (s.target == FlowTarget::Surface) {
        const ON_Surface* srf = nullptr;
        std::shared_ptr<const ON_Surface> keep;
        bool flipped = false;
        if (const auto* b = ON_Brep::Cast(target); b && b->m_F.Count() > 0) {
            keep.reset(b->m_F[0].DuplicateSurface());
            flipped = st::sheetFlipped(*b, 0);
        } else if ((srf = ON_Surface::Cast(target))) {
            keep.reset(srf->DuplicateSurface());
        }
        if (!keep) return out.why = "Surface: the target must be a surface or a polysurface.", std::move(out);
        const st::SheetMap map = st::SheetMap::fit(keep, flipped);
        if (!map.ok() || !(map.lengthX > 0)) return out.why = "Surface: it has no length to flow along.", std::move(out);
        const int n = s.repeat > 0 ? s.repeat : std::max(1, int(std::lround(map.lengthX / L)));
        out.copies = n, out.stretch = map.lengthX / (n * L);
        const double Ym = map.startY + 0.5 * map.lengthY;
        for (int k = 0; k < n; ++k)
            for (int j = 0; j < layers; ++j) {
                const Morph m = [&, k, j](const ON_3dPoint& p) {
                    const double X = map.startX + (k * L + (p.x - x0)) * out.stretch;
                    const double u = (X - map.startX) / map.lengthX;
                    const double g = gradeAt(u, map.closedX);
                    return map.point(X, Ym + (layerShift(j) + (p.y - cy)) * g, p.z * g);
                };
                for (const ON_Geometry* g : design)
                    if (g) add(*g, m);
            }
        return out;
    }
    // Along a curve: the target's, or a ring, oval or Moebius circle made here (in the xz plane: the finger along y).
    std::unique_ptr<ON_Curve> made;
    const ON_Curve* curve = ON_Curve::Cast(target);
    if (!curve) {
        if (s.target == FlowTarget::Curve) return out.why = "Curve: the target must be a curve.", std::move(out);
        const int n = std::max(1, s.repeat);
        const double D = s.diameter > 0 ? s.diameter : n * L / ON_PI;
        // Starting at the bottom, so the design's middle lands at the top.
        const ON_Plane pl(ON_3dPoint::Origin, -ON_3dVector::ZAxis, ON_3dVector::XAxis);
        if (s.target == FlowTarget::Bangle) {
            ON_Ellipse e(pl, 0.5 * D * 0.86, 0.5 * D);
            auto nc = std::make_unique<ON_NurbsCurve>();
            e.GetNurbForm(*nc);
            made = std::move(nc);
        } else {
            made = std::make_unique<ON_ArcCurve>(ON_Circle(pl, 0.5 * D));
        }
        curve = made.get();
    }
    const CurveFrames frames(*curve, nullptr, 720);
    if (!frames.ok()) return out.why = "The target curve has no length.", std::move(out);
    const double Lt = frames.length();
    const bool closed = frames.closed();
    const int n = s.repeat > 0 ? s.repeat : std::max(1, int(std::lround(Lt / L)));
    out.copies = n, out.stretch = Lt / (n * L);
    // Out: the side of the curve away from its middle (a ring's outside, a facade arc's convex side).
    const ON_Plane f0 = frames.at(0.25 * Lt);
    const double side = (f0.origin - frames.middle()) * f0.yaxis < 0 ? -1 : 1;
    const double turns = s.target == FlowTarget::Mobius ? s.halfTurns : 0;
    for (int k = 0; k < n; ++k)
        for (int j = 0; j < layers; ++j) {
            const Morph m = [&, k, j](const ON_3dPoint& p) {
                const double len = (k * L + (p.x - x0)) * out.stretch;
                const double u = len / Lt;
                const double g = gradeAt(u, closed);
                const ON_Plane f = frames.at(len);
                const double phi = turns * ON_PI * u;
                const double a = (layerShift(j) + (p.y - cy)) * g, o = p.z * g;
                const double A = a * std::cos(phi) - o * std::sin(phi), O = a * std::sin(phi) + o * std::cos(phi);
                return f.origin + f.zaxis * A + f.yaxis * (side * O);
            };
            for (const ON_Geometry* g : design)
                if (g) add(*g, m);
        }
    return out;
}

}  // namespace dn::jewelnodes
