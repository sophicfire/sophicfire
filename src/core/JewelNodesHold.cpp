// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-1: prongs, bezels, galleries, baskets, grooves and holes for any piece. See core/JewelNodes.h.
#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"
#include "core/JewelNodes.h"
#include "core/JewelryPave.h"
#include "core/Pipe.h"
#include "core/ScaleDecor.h"
#include "core/SurfaceTools.h"

namespace dn::jewelnodes {

namespace {

ON_3dVector unitOr(ON_3dVector v, const ON_3dVector& fallback) { return v.Unitize() ? v : fallback; }
ON_2dPoint P2(double x, double y) { return ON_2dPoint(x, y); }

// How far a convex outline about its origin reaches along angle a (radians).
double reach(const std::vector<ON_2dPoint>& o, double a)
{
    const ON_2dVector d(std::cos(a), std::sin(a));
    double best = 0;
    for (size_t i = 0; i < o.size(); ++i) {
        const ON_2dPoint p = o[i], q = o[(i + 1) % o.size()];
        const ON_2dVector e = q - p;
        const double den = d.x * e.y - d.y * e.x;
        if (std::abs(den) < 1e-300) continue;
        const double r = (p.x * e.y - p.y * e.x) / den;
        const double f = (p.x * d.y - p.y * d.x) / den;
        if (r > 0 && f >= -1e-9 && f <= 1 + 1e-9) best = std::max(best, r);
    }
    if (best <= 0)
        for (const auto& p : o) best = std::max(best, std::hypot(p.x, p.y));
    return best;
}

double across(const st::PieceShape& p) { return std::max(1e-9, p.across()); }

std::unique_ptr<ON_Brep> cylinder(const ON_3dPoint& base, const ON_3dVector& axis, double radius, double height)
{
    if (!(radius > 0) || !(height > 0)) return nullptr;
    ON_Plane pl(base, unitOr(axis, ON_3dVector::ZAxis));
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(ON_Cylinder(ON_Circle(pl, radius), height), true, true));
    if (b && b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return b;
}

std::unique_ptr<ON_Brep> ball(const ON_3dPoint& c, double r)
{
    if (!(r > 0)) return nullptr;
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(c, r)));
    if (b && b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return b;
}

// A prism of planar faces from two quads (bottom, top; each counterclockwise seen from above).
std::unique_ptr<ON_Brep> block(const std::vector<ON_3dPoint>& bottom, const std::vector<ON_3dPoint>& top)
{
    std::vector<ON_3dPoint> pts = bottom;
    pts.insert(pts.end(), top.begin(), top.end());
    const int m = int(bottom.size());
    std::vector<std::vector<int>> faces;
    std::vector<int> b, t;
    for (int i = m - 1; i >= 0; --i) b.push_back(i);
    for (int i = 0; i < m; ++i) t.push_back(m + i);
    faces.push_back(b), faces.push_back(t);
    for (int i = 0; i < m; ++i) faces.push_back({i, (i + 1) % m, m + (i + 1) % m, m + i});
    double vol = 0;
    for (const auto& fc : faces)
        for (size_t i = 1; i + 1 < fc.size(); ++i)
            vol += ON_3dVector(pts[size_t(fc[0])]) * ON_CrossProduct(ON_3dVector(pts[size_t(fc[i])]), ON_3dVector(pts[size_t(fc[i + 1])]));
    if (vol < 0)
        for (auto& fc : faces) std::reverse(fc.begin(), fc.end());
    return polyhedronBrep(pts, faces, 1e-7 * (1 + pts[0].DistanceTo(ON_3dPoint::Origin)));
}

// A tube along a straight run (sampled so the cubic tube follows it).
std::unique_ptr<ON_Brep> rod(const std::vector<ON_3dPoint>& path, double r, double tol)
{
    std::vector<ON_3dPoint> pts;
    for (size_t i = 0; i + 1 < path.size(); ++i)
        for (int k = 0; k < 4; ++k) pts.push_back(path[i] + (path[i + 1] - path[i]) * (k / 4.0));
    pts.push_back(path.back());
    return tubeThrough(pts, std::vector<double>(pts.size(), r), false, tol);
}

// Where prongs go round a piece: angles (radians, in its frame).
std::vector<double> roundAngles(const st::PieceShape& p, int n, double turnDeg)
{
    std::vector<double> a;
    const double turn = turnDeg * ON_PI / 180;
    n = std::max(1, n);
    if (n == 4) {
        double hx = 0, hy = 0;
        for (const auto& q : p.outline) hx = std::max(hx, std::abs(q.x)), hy = std::max(hy, std::abs(q.y));
        const double c = std::atan2(hy, hx);
        for (double v : {c, ON_PI - c, ON_PI + c, 2 * ON_PI - c}) a.push_back(v + turn);
    } else {
        for (int i = 0; i < n; ++i) a.push_back(ON_PI / n + 2 * ON_PI * i / n + turn);
    }
    return a;
}

// A tall piece (a ball, an egg, a standing stone): its prongs bend in over its shoulder instead of standing up past it.
bool tall(const st::PieceShape& p) { return !p.gem && p.top - p.waistTop > 0.25 * across(p); }
constexpr double kShoulder = 0.55;  // the tip's height over the widest part, as a share of the piece's height above it

double prongTop(const st::PieceShape& p, const ProngSet& s)
{
    if (s.height > 0) return (p.gem ? p.waistTop : p.top) + s.height;
    if (tall(p)) return p.waistTop + kShoulder * (p.top - p.waistTop);
    if (p.gem) return p.waistTop + 0.6 * (p.top - p.waistTop) + 0.25 * s.diameter;
    return p.top + 0.5 * s.diameter;
}

// Card 66E-2: a claw on a gem as a jeweller makes it: straight up the pavilion from its foot to the girdle, then bent in
// over the crown so its tip reaches just past the girdle (not a straight post standing beside the stone). `r`: the
// prong's middle at its foot, out from the gem's axis along angle a; `girdleR`: the girdle there; `girdleTop`: the
// girdle's top, `zt` the tip's middle, both along the gem's z.
void bentClaw(const ON_Plane& f, double a, double r, double girdleR, double zb, double girdleTop, double zt, double D, double gemWidth, double tol,
              std::vector<std::unique_ptr<ON_Brep>>& out)
{
    const ON_3dVector R = std::cos(a) * f.xaxis + std::sin(a) * f.yaxis;
    auto P = [&](double radial, double z) { return f.origin + R * radial + f.zaxis * z; };
    // The tip's inner side past the girdle by 6 % of the stone (at least 0.2): 66E's grip asks 0.1 or 6 %.
    const double past = std::max(0.2, 0.06 * gemWidth);
    const double rTip = std::min(r, girdleR - past + 0.5 * D);
    const double zg = std::max(zb + 0.1 * D, std::min(girdleTop, zt - 0.4 * D));
    std::vector<ON_3dPoint> path;
    for (int j = 0; j <= 4; ++j) path.push_back(P(r, zb + (zg - zb) * j / 4.0));
    for (int j = 1; j <= 6; ++j) {
        const double u = j / 6.0, e = 1 - (1 - u) * (1 - u);  // eased: the bend tightest at the top
        path.push_back(P(r + (rTip - r) * e, zg + (zt - zg) * u));
    }
    // One solid a claw: a round wire along the bend (its points the curve's control points), its ends rounded.
    ON_NurbsCurve cv(3, false, 4, int(path.size()));
    for (int i = 0; i < int(path.size()); ++i) cv.SetCV(i, path[size_t(i)]);
    if (ON_MakeClampedUniformKnotVector(4, int(path.size()), cv.m_knot, 1.0)) {
        PipeResult pr = makePipe(cv, {{cv.PointAtStart(), 0.5 * D}, {cv.PointAtEnd(), 0.5 * D}}, PipeCap::Round, std::max(tol, 1e-4 * gemWidth));
        if (pr.brep) {
            out.push_back(std::move(pr.brep));
            return;
        }
    }
    if (auto b = tubeThrough(path, std::vector<double>(path.size(), 0.5 * D), false, tol)) out.push_back(std::move(b));
    if (auto b = ball(path.back(), 0.5 * D)) out.push_back(std::move(b));
}

// Whether a prong type bends in over a gem's crown (round and claw prongs; a V guards a corner, a tab, a bead and a
// button are their own shapes).
bool bendsOverGem(ProngType t) { return t == ProngType::Round || t == ProngType::Claw; }

// One prong at radius r and angle a in a piece's frame (or at a point: r 0 in a frame standing on it).
void prongAt(const ON_Plane& f, double a, double r, double zb, double zt, double zTopFace, const ProngSet& s, std::vector<std::unique_ptr<ON_Brep>>& out)
{
    const double D = s.diameter;
    const ON_3dVector R = std::cos(a) * f.xaxis + std::sin(a) * f.yaxis;
    const ON_3dVector T = ON_CrossProduct(f.zaxis, R);
    auto P = [&](double radial, double tangential, double z) { return f.origin + R * radial + T * tangential + f.zaxis * z; };
    auto batch18 = [&](ProngShape shape, double radial, double tangential, double dia) {
        ProngSettings ps;
        ps.diameter = dia, ps.shape = shape;
        Prong pr;
        pr.axis = f.zaxis, pr.base = P(radial, tangential, zb), pr.length = zt - zb, pr.outward = R;
        if (auto b = prongSolid(pr, ps, 1)) out.push_back(std::move(b));
    };
    switch (s.type) {
    case ProngType::Round: batch18(ProngShape::Round, r + 0.25 * D, 0, D); break;
    case ProngType::Claw: batch18(ProngShape::Claw, r + 0.25 * D, 0, D); break;
    case ProngType::V: batch18(ProngShape::V, r, 0, D); break;
    case ProngType::Double:
        batch18(ProngShape::Round, r + 0.2 * D, -0.45 * D, 0.65 * D);
        batch18(ProngShape::Round, r + 0.2 * D, 0.45 * D, 0.65 * D);
        break;
    case ProngType::Flat: {
        // A tab: wide round the outline, thin across it, its top leaning in over the piece.
        const double w = 0.65 * D, t = 0.6 * D, lean = 0.25 * D;
        std::vector<ON_3dPoint> bottom{P(r, -w, zb), P(r + t, -w, zb), P(r + t, w, zb), P(r, w, zb)};
        std::vector<ON_3dPoint> top{P(r - lean, -w, zt), P(r + t - lean * 0.3, -w, zt), P(r + t - lean * 0.3, w, zt), P(r - lean, w, zt)};
        if (auto b = block(bottom, top)) out.push_back(std::move(b));
        break;
    }
    case ProngType::Bead: {
        // A bead raised on a short post, half over the piece's edge.
        const double zc = std::max(zb + 0.5 * D, zTopFace + 0.15 * D);
        if (auto b = ball(P(r + 0.1 * D, 0, zc), 0.5 * D)) out.push_back(std::move(b));
        if (auto b = cylinder(P(r + 0.1 * D, 0, zb), f.zaxis, 0.3 * D, zc - zb)) out.push_back(std::move(b));
        break;
    }
    case ProngType::Button: {
        // A point fixing: an arm from behind, a clamp disc on the face and one behind the piece.
        const double disc = 1.3 * D, thick = 0.35 * D;
        const ON_3dPoint c = P(r, 0, 0);
        auto Z = [&](double z) { return c + f.zaxis * z; };
        if (auto b = cylinder(Z(zb), f.zaxis, 0.5 * D, zTopFace - zb)) out.push_back(std::move(b));
        if (auto b = cylinder(Z(zTopFace), f.zaxis, disc, thick)) out.push_back(std::move(b));
        break;
    }
    }
}

}  // namespace

// ---------------------------------------------------------------- prongs

const std::vector<std::string>& prongTypeNames()
{
    static const std::vector<std::string> n{"Round", "Claw", "V", "Flat", "Double", "Bead", "Button"};
    return n;
}
std::optional<ProngType> prongTypeNamed(const std::string& text)
{
    const int i = namedIndex(text, prongTypeNames());
    if (i < 0) return std::nullopt;
    return ProngType(i);
}

std::vector<std::unique_ptr<ON_Brep>> prongs(const std::vector<st::PieceShape>& pieces, const std::vector<ON_3dPoint>& points,
                                             const ProngSet& s, const ON_3dVector& up)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const double D = s.diameter;
    if (!(D > 0)) return out;
    const double belowDefault = s.type == ProngType::Button ? 4 * D : D;
    const double below = s.below >= 0 ? s.below : belowDefault;
    // Gems held the classic way (no points, a batch 18 shape): batch 18's prongs, shared or not, exactly.
    std::vector<st::PieceShape> others;
    if (points.empty() && (s.type == ProngType::Round || s.type == ProngType::Claw || s.type == ProngType::V)) {
        std::vector<st::PieceShape> gems;
        for (const auto& p : pieces) (p.gem ? gems : others).push_back(p);
        if (!gems.empty() && bendsOverGem(s.type)) {
            // Card 66E-2: batch 18's layout (where the claws go on each cut), each claw bent in over the crown and down
            // to the culet (s.below further only when asked).
            std::vector<GemInfo> gi;
            for (const auto& p : gems) gi.push_back(*p.gem);
            const double k = gi.front().scale > 0 ? gi.front().scale : 1;
            ProngSettings ps;
            ps.count = s.count, ps.diameter = D / k, ps.height = s.height / k, ps.below = s.below > 0 ? s.below / k : 0, ps.angle = s.angle;
            ps.shape = s.type == ProngType::Claw ? ProngShape::Claw : ProngShape::Round;
            for (const Prong& pr : prongLayout(gi, ps)) {
                const st::PieceShape& p = gems[size_t(pr.gems.front())];
                const ON_Plane& f = p.frame;
                const ON_3dVector off = pr.base - f.origin;
                double u = off * f.xaxis, v = off * f.yaxis;
                const double a = std::atan2(v, u), r = std::hypot(u, v);
                const double zb = off * f.zaxis, zt = zb + pr.length;
                bentClaw(f, a, r, reach(p.outline, a), zb, p.waistTop, zt, D, p.gem->spec.width * k, 1e-6 * (1 + across(p)), out);
            }
        } else if (!gems.empty()) {
            st::HoldSettings hs;
            hs.style = st::HoldStyle::Prongs, hs.count = s.count, hs.diameter = D, hs.angle = s.angle;
            hs.shape = s.type == ProngType::Claw ? ProngShape::Claw : s.type == ProngType::V ? ProngShape::V : ProngShape::Round;
            hs.height = s.height, hs.below = s.below;
            for (auto& b : st::hold(gems, hs)) out.push_back(std::move(b));
        }
    } else {
        others = pieces;
    }
    if (points.empty()) {
        for (const auto& p : others) {
            const double zb = p.bottom - below, zt = prongTop(p, s);
            const bool bend = tall(p) && s.height <= 0 && (s.type == ProngType::Round || s.type == ProngType::Claw || s.type == ProngType::Double);
            for (double a : roundAngles(p, s.count, s.angle)) {
                if (!bend) {
                    prongAt(p.frame, a, reach(p.outline, a), zb, zt, p.top, s, out);
                    continue;
                }
                // Up past the widest part, then in over the shoulder (as on a round surface), a round tip.
                const double r = reach(p.outline, a) + 0.25 * D;
                const ON_3dVector R = std::cos(a) * p.frame.xaxis + std::sin(a) * p.frame.yaxis;
                std::vector<ON_3dPoint> path;
                for (int j = 0; j <= 4; ++j) path.push_back(p.frame.origin + R * r + p.frame.zaxis * (zb + (p.waistTop - zb) * j / 4.0));
                for (int j = 1; j <= 6; ++j) {
                    const double u = j / 6.0, h = kShoulder * u;
                    path.push_back(p.frame.origin + R * (r * std::sqrt(1 - h * h) + 0.25 * D * u) + p.frame.zaxis * (p.waistTop + (zt - p.waistTop) * u));
                }
                if (auto b = tubeThrough(path, std::vector<double>(path.size(), 0.5 * D), false, 1e-6 * (1 + across(p)))) out.push_back(std::move(b));
                if (auto b = ball(path.back(), 0.5 * D)) out.push_back(std::move(b));
            }
        }
        return out;
    }
    // At the points: on the piece each is nearest, where it is in that piece's frame.
    for (const ON_3dPoint& q : points) {
        const st::PieceShape* near = nullptr;
        double best = ON_DBL_MAX;
        for (const auto& p : pieces) {
            const double d = p.frame.origin.DistanceTo(q);
            if (d < best) best = d, near = &p;
        }
        if (near) {
            double u = 0, v = 0;
            near->frame.ClosestPointTo(q, &u, &v);
            const double a = std::atan2(v, u), r = std::hypot(u, v);
            if (near->gem && bendsOverGem(s.type)) {
                // Card 66E-2: on a gem, a claw bent in over the crown, its foot at the culet (not a diameter below it).
                const double k = near->gem->scale > 0 ? near->gem->scale : 1;
                bentClaw(near->frame, a, r + 0.25 * D, reach(near->outline, a), near->bottom - std::max(0.0, s.below), near->waistTop, prongTop(*near, s), D,
                         near->gem->spec.width * k, 1e-6 * (1 + across(*near)), out);
                continue;
            }
            prongAt(near->frame, a, r, near->bottom - below, prongTop(*near, s), near->top, s, out);
        } else {
            const ON_Plane f(q, unitOr(up, ON_3dVector::ZAxis));
            const double zt = s.height > 0 ? s.height : 3 * D;
            prongAt(f, 0, 0, -below, s.type == ProngType::Button ? 0 : zt, 0, s, out);
        }
    }
    return out;
}

// ---------------------------------------------------------------- bezels

const std::vector<std::string>& bezelKindNames()
{
    static const std::vector<std::string> n{"Single", "Double", "Outer", "Sweep"};
    return n;
}
std::optional<BezelKind> bezelKindNamed(const std::string& text)
{
    const int i = namedIndex(text, bezelKindNames());
    if (i < 0) return std::nullopt;
    return BezelKind(i);
}

std::vector<std::unique_ptr<ON_Brep>> bezels(const std::vector<st::PieceShape>& pieces, const BezelSet& s)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    if (!(s.wall > 0)) return out;
    // The single wall (batch 18's bezel on gems, a surround with a lip on anything else).
    if (s.kind == BezelKind::Single || s.kind == BezelKind::Double || s.kind == BezelKind::Sweep) {
        st::HoldSettings hs;
        hs.style = st::HoldStyle::Bezel, hs.wall = s.wall, hs.lip = s.lip, hs.height = s.height, hs.diameter = s.wall;
        for (auto& b : st::hold(pieces, hs)) out.push_back(std::move(b));
    }
    for (const auto& p : pieces) {
        const double zTop = p.gem ? p.waistTop + 0.35 * (p.top - p.waistTop) : p.top;
        const double zBot = s.height > 0 ? zTop - s.height : (p.gem ? 0.5 * p.bottom : p.bottom);
        const double t = s.wall;
        if (s.kind == BezelKind::Double) {
            // A second, lower wall outside the first, joined to it by a floor: a stepped double bezel.
            const double g = s.gap > 0 ? s.gap : 0.5 * t, zm = zTop - 0.45 * (zTop - zBot), fl = 0.8 * t;
            std::vector<std::pair<double, double>> prof{{t, zBot}, {2 * t + g, zBot}, {2 * t + g, zm}, {t + g, zm}, {t + g, zBot + fl}, {t, zBot + fl}};
            if (auto b = outlineRings(p.outline, prof, p.frame, false)) out.push_back(std::move(b));
        } else if (s.kind == BezelKind::Outer) {
            // An outer ring round the piece's widest part, with a ledge in under it for the piece to sit on.
            const double zw = p.gem ? -std::abs(p.waistTop) : 0, lip = std::max(s.lip, 0.4 * t);
            std::vector<std::pair<double, double>> prof{{-lip, zBot}, {t, zBot}, {t, zw + 0.5 * t}, {0, zw + 0.5 * t}, {0, zw}, {-lip, zw}};
            if (auto b = outlineRings(p.outline, prof, p.frame, false)) out.push_back(std::move(b));
        }
    }
    return out;
}

std::unique_ptr<ON_Brep> bezelAlong(const ON_Curve& outline, const BezelSet& s, bool outside, std::string* why)
{
    std::vector<ON_2dPoint> poly;
    ON_Plane plane;
    if (!polygonOf(outline, poly, plane, 240)) {
        if (why) *why = "Outline: a closed curve.";
        return nullptr;
    }
    const double t = s.wall, h = s.height > 0 ? s.height : 3 * t, l = std::max(0.0, s.lip), ledge = std::max(0.5 * t, std::min(t, 2 * l));
    std::vector<std::pair<double, double>> prof;
    if (!outside) prof = {{0, 0}, {t, 0}, {t, h}, {-l, h}, {-l, h - ledge}, {0, h - ledge}};
    else prof = {{0, 0}, {0, h - ledge}, {l, h - ledge}, {l, h}, {-t, h}, {-t, 0}};
    if (l <= 0) prof = outside ? std::vector<std::pair<double, double>>{{0, 0}, {0, h}, {-t, h}, {-t, 0}}
                               : std::vector<std::pair<double, double>>{{0, 0}, {t, 0}, {t, h}, {0, h}};
    auto b = outlineRings(poly, prof, plane, false);
    if (!b && why) *why = "The wall could not be made along that outline (too tight a corner for its thickness?).";
    return b;
}

// ---------------------------------------------------------------- gallery

const std::vector<std::string>& galleryKindNames()
{
    static const std::vector<std::string> n{"Posts", "Cross", "Arches", "Net"};
    return n;
}
std::optional<GalleryKind> galleryKindNamed(const std::string& text)
{
    const int i = namedIndex(text, galleryKindNames());
    if (i < 0) return std::nullopt;
    return GalleryKind(i);
}

std::vector<std::unique_ptr<ON_Brep>> gallery(const std::vector<st::PieceShape>& pieces, const GallerySet& s, double tol, std::string* why)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const double bar = std::max(1e-9, s.bar);
    for (const auto& p : pieces) {
        const double zTop = (p.gem ? -std::abs(p.waistTop) : p.bottom) - 0.5 * bar;
        const double depth = s.depth > 0 ? s.depth : 0.6 * across(p);
        const double zBot = zTop - depth;
        const ON_Plane& f = p.frame;
        if (s.kind == GalleryKind::Net) {
            // A plate under the piece, its outline a little in from the piece's, with openings.
            std::vector<ON_3dPoint> loop;
            for (const auto& q : p.outline) loop.push_back(f.PointAt(q.x, q.y) + f.zaxis * (zTop - s.thickness));
            if (loop.size() < 3) continue;
            loop.push_back(loop.front());
            ON_Polyline pl;
            for (const auto& q : loop) pl.Append(q);
            ON_PolylineCurve outline(pl);
            ON_Plane at(f.origin + f.zaxis * (zTop - s.thickness), f.xaxis, f.yaxis);
            st::LatticeSettings ls;
            ls.kind = s.pattern == "Hex" || s.pattern == "hex" || s.pattern == "Honeycomb" ? st::LatticeKind::Hex : st::LatticeKind::Voronoi;
            ls.cell = s.cell, ls.frame = s.frame, ls.thickness = s.thickness, ls.tol = tol;
            st::LatticeResult r = s.cells.empty() ? st::latticeFlat(outline, at, ls) : st::latticeFromCells(outline, s.cells, at, ls);
            if (r.brep) out.push_back(std::move(r.brep));
            else if (why) *why = r.why;
            continue;
        }
        // Two rails (the top one under the piece, the foot smaller) and what stands between them.
        std::vector<ON_2dPoint> foot;
        for (const auto& q : p.outline) foot.emplace_back(q.x * s.taper, q.y * s.taper);
        const double hb = 0.5 * bar;
        std::vector<std::pair<double, double>> rail{{-hb, -hb}, {hb, -hb}, {hb, hb}, {-hb, hb}};
        auto railAt = [&](const std::vector<ON_2dPoint>& o, double z) {
            std::vector<std::pair<double, double>> pr;
            for (auto [d, dz] : rail) pr.push_back({d, z + dz});
            return outlineRings(o, pr, f, false);
        };
        if (auto b = railAt(p.outline, zTop)) out.push_back(std::move(b));
        if (auto b = railAt(foot, zBot)) out.push_back(std::move(b));
        const int n = std::max(3, s.count);
        auto topAt = [&](double a) {
            const double r = reach(p.outline, a);
            return f.origin + (std::cos(a) * f.xaxis + std::sin(a) * f.yaxis) * r + f.zaxis * zTop;
        };
        auto botAt = [&](double a) {
            const double r = reach(foot, a);
            return f.origin + (std::cos(a) * f.xaxis + std::sin(a) * f.yaxis) * r + f.zaxis * zBot;
        };
        const double r0 = 0.4 * bar;
        for (int i = 0; i < n; ++i) {
            const double a = ON_PI / n + 2 * ON_PI * i / n, a2 = a + 2 * ON_PI / n;
            if (auto b = rod({botAt(a), topAt(a)}, r0, tol)) out.push_back(std::move(b));
            if (s.kind == GalleryKind::Cross) {
                if (auto b = rod({botAt(a), topAt(a2)}, 0.8 * r0, tol)) out.push_back(std::move(b));
                if (auto b = rod({topAt(a), botAt(a2)}, 0.8 * r0, tol)) out.push_back(std::move(b));
            } else if (s.kind == GalleryKind::Arches) {
                // An arch from the foot between two posts, its crown just under the top rail.
                std::vector<ON_3dPoint> arch;
                const int k = 12;
                for (int j = 0; j <= k; ++j) {
                    const double u = double(j) / k;
                    const double am = a + (a2 - a) * u;
                    const double rise = std::sin(ON_PI * u);
                    const double h = zBot + (zTop - zBot - 1.6 * bar) * std::sqrt(std::max(0.0, rise));
                    const double share = (h - zBot) / std::max(1e-12, zTop - zBot);
                    const double r = reach(foot, am) + (reach(p.outline, am) - reach(foot, am)) * share;
                    arch.push_back(f.origin + (std::cos(am) * f.xaxis + std::sin(am) * f.yaxis) * r + f.zaxis * h);
                }
                if (auto b = tubeThrough(arch, std::vector<double>(arch.size(), 0.7 * r0), false, tol)) out.push_back(std::move(b));
            }
        }
    }
    if (out.empty() && why && why->empty()) *why = "No gallery could be made for those pieces.";
    return out;
}

// ---------------------------------------------------------------- basket

const std::vector<std::string>& basketKindNames()
{
    static const std::vector<std::string> n{"Basket", "Lantern"};
    return n;
}
std::optional<BasketKind> basketKindNamed(const std::string& text)
{
    const int i = namedIndex(text, basketKindNames());
    if (i < 0) return std::nullopt;
    return BasketKind(i);
}

std::vector<std::unique_ptr<ON_Brep>> basket(const std::vector<st::PieceShape>& pieces, const BasketSet& s, double tol)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const double D = s.diameter;
    if (!(D > 0)) return out;
    const bool lantern = s.kind == BasketKind::Lantern;
    for (const auto& p : pieces) {
        const ON_Plane& f = p.frame;
        const double zG = p.gem ? -std::abs(p.waistTop) : 0;  // under the widest part
        const double depth = s.depth > 0 ? s.depth : 0.7 * across(p);
        const double zF = zG - depth;
        ProngSet ps;
        ps.diameter = D, ps.height = 0;
        const double zt = prongTop(p, ps);
        const double half = 0.5 * across(p);
        // A prong's (or a rail's) distance out at height share u (0 foot, 1 girdle) and angle a.
        auto out_ = [&](double a, double u) {
            const double r = reach(p.outline, a) + 0.25 * D;
            const double rf = s.base * reach(p.outline, a);
            return rf + (r - rf) * u + (lantern ? s.bulge * half * std::sin(ON_PI * u) : 0);
        };
        auto at = [&](double a, double radial, double z) { return f.origin + (std::cos(a) * f.xaxis + std::sin(a) * f.yaxis) * radial + f.zaxis * z; };
        for (double a : roundAngles(p, s.count, s.angle)) {
            std::vector<ON_3dPoint> path;
            const int k = lantern ? 14 : 6;
            for (int j = 0; j <= k; ++j) {
                const double u = double(j) / k;
                path.push_back(at(a, out_(a, u), zF + (zG - zF) * u));
            }
            // On up past the girdle to the tip, leaning in a little (in over the shoulder of a tall piece).
            const double r = reach(p.outline, a) + 0.25 * D;
            for (int j = 1; j <= 4; ++j) {
                const double u = j / 4.0;
                const double h = kShoulder * u, rr = tall(p) ? (r - 0.25 * D) * std::sqrt(1 - h * h) + 0.25 * D : r - 0.15 * D * u;
                path.push_back(at(a, rr, zG + (zt - zG) * u));
            }
            if (auto b = tubeThrough(path, std::vector<double>(path.size(), 0.5 * D), false, tol)) out.push_back(std::move(b));
            if (auto b = ball(path.back(), 0.5 * D)) out.push_back(std::move(b));
        }
        // The rails: the foot ring and `rails` rings up the basket.
        const int rails = std::max(0, s.rails);
        for (int k = 0; k <= rails; ++k) {
            const double u = k == 0 ? 0.0 : double(k) / (rails + 1);
            std::vector<ON_3dPoint> ring;
            const int m = 48;
            for (int j = 0; j < m; ++j) {
                const double a = 2 * ON_PI * j / m;
                ring.push_back(at(a, out_(a, std::min(u, 0.95)), zF + (zG - zF) * std::min(u, 0.95)));
            }
            if (auto b = tubeThrough(ring, std::vector<double>(ring.size(), 0.4 * D), true, tol)) out.push_back(std::move(b));
        }
    }
    return out;
}

// ---------------------------------------------------------------- groove

const std::vector<std::string>& grooveKindNames()
{
    static const std::vector<std::string> n{"Channel", "Claw", "BrightCut", "Flow"};
    return n;
}
std::optional<GrooveKind> grooveKindNamed(const std::string& text)
{
    const int i = namedIndex(text, grooveKindNames());
    if (i < 0) return std::nullopt;
    return GrooveKind(i);
}

std::vector<std::unique_ptr<ON_Brep>> groove(const ON_Curve& a, const ON_Curve* b, const GrooveSet& s, std::string* why)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const double La = arcLength(a, a.Domain().Min(), a.Domain().Max());
    if (!(La > 0)) {
        if (why) *why = "The curve has no length.";
        return out;
    }
    const bool closed = a.IsClosed() && (!b || b->IsClosed());
    // The stations: the middle between the rails, the width there, and a frame (x along, y across, z up).
    struct Station {
        ON_3dPoint mid;
        double w = 0;
        ON_3dVector t, y, z;
    };
    std::vector<Station> st;
    double typical = s.width;
    if (b) {
        const ON_3dPoint p = a.PointAt(a.Domain().Mid());
        typical = p.DistanceTo(b->PointAt(closestParameter(*b, p)));
    }
    if (!(typical > 0)) {
        if (why) *why = b ? "The two curves touch: no room for a groove." : "Width: give the groove's width (one curve).";
        return out;
    }
    const int n = std::clamp(int(La / (typical / 3)), 16, 400);
    std::vector<double> lens;
    for (int i = 0; i < (closed ? n : n + 1); ++i) lens.push_back(La * i / n);
    const auto ts = parametersAtLengths(a, lens);
    std::vector<ON_3dPoint> mids;
    std::vector<double> widths;
    std::vector<ON_3dVector> sideDirs;
    for (double t : ts) {
        const ON_3dPoint pa = a.PointAt(t);
        if (b) {
            const ON_3dPoint pb = b->PointAt(closestParameter(*b, pa));
            mids.push_back(0.5 * (pa + pb));
            widths.push_back(pa.DistanceTo(pb));
            sideDirs.push_back(pb - pa);
        } else {
            mids.push_back(pa);
            widths.push_back(s.width);
            sideDirs.push_back(ON_3dVector::UnsetVector);
        }
    }
    const int m = int(mids.size());
    for (int i = 0; i < m; ++i) {
        Station q;
        q.mid = mids[size_t(i)], q.w = widths[size_t(i)];
        const ON_3dPoint prev = closed ? mids[size_t((i + m - 1) % m)] : mids[size_t(std::max(0, i - 1))];
        const ON_3dPoint next = closed ? mids[size_t((i + 1) % m)] : mids[size_t(std::min(m - 1, i + 1))];
        q.t = unitOr(next - prev, ON_3dVector::XAxis);
        ON_3dVector up = s.up;
        if (s.surface) {
            ON_3dPoint on;
            ON_3dVector nn;
            if (surfaceFrameAt(*s.surface, q.mid, on, nn)) up = nn;
        }
        q.z = unitOr(up - (up * q.t) * q.t, ON_3dVector::ZAxis);
        q.y = ON_CrossProduct(q.z, q.t);
        st.push_back(q);
    }
    // The section (y across, z up) at width w.
    const double above = std::max(s.above, 1e-9);
    auto section = [&](double w) {
        const double d = s.depth > 0 ? s.depth : 0.8 * w;
        const double h = 0.5 * w;
        std::vector<ON_2dPoint> sec;
        switch (s.kind) {
        case GrooveKind::Channel:
        case GrooveKind::Claw: sec = {P2(-h, -d), P2(h, -d), P2(h, above), P2(-h, above)}; break;
        case GrooveKind::BrightCut: {
            const double bev = s.bevel > 0 ? s.bevel : w / 3;
            sec = {P2(-h, -d), P2(h, -d), P2(h, -bev), P2(h + bev, 0), P2(h + bev, above), P2(-h - bev, above), P2(-h - bev, 0), P2(-h, -bev)};
            break;
        }
        case GrooveKind::Flow: {
            const double r = std::min(h, d);
            const int k = 8;
            for (int j = 0; j <= k; ++j) {
                const double ang = ON_PI + ON_PI * j / k;
                sec.emplace_back(h * std::cos(ang), -d + r + r * std::sin(ang));
            }
            sec.emplace_back(h, above);
            sec.emplace_back(-h, above);
            break;
        }
        }
        return sec;
    };
    std::vector<std::vector<ON_3dPoint>> rows;
    for (const auto& q : st) {
        std::vector<ON_3dPoint> row;
        for (const auto& c : section(q.w)) row.push_back(q.mid + q.y * c.x + q.z * c.y);
        rows.push_back(std::move(row));
    }
    if (auto c = loftRows(rows, false, closed, s.tol)) out.push_back(std::move(c));
    else if (why) *why = "The groove could not be made (the rails cross, or turn too tightly for its width?).";
    if (s.kind == GrooveKind::Claw && !st.empty()) {
        // Scallops bitten into both walls every pitch: the metal left between them stands as claws.
        double L = 0;
        std::vector<double> run{0};
        for (size_t i = 1; i < st.size(); ++i) run.push_back(L += st[i].mid.DistanceTo(st[i - 1].mid));
        const double pitch = s.pitch > 0 ? s.pitch : typical;
        const int k = std::max(1, int(std::lround(L / pitch)));
        for (int j = 0; j < (closed ? k : k + 1); ++j) {
            const double at = L * j / k;
            size_t i = size_t(std::lower_bound(run.begin(), run.end(), at) - run.begin());
            i = std::min(i, st.size() - 1);
            const Station& q = st[i];
            const double d = s.depth > 0 ? s.depth : 0.8 * q.w;
            for (double side : {-1.0, 1.0})
                if (auto c = cylinder(q.mid + q.y * (side * 0.5 * q.w) - q.z * (0.6 * d), q.z, 0.22 * q.w, 0.6 * d + above)) out.push_back(std::move(c));
        }
    }
    return out;
}

// ---------------------------------------------------------------- holes

const std::vector<std::string>& holeKindNames()
{
    static const std::vector<std::string> n{"Seat", "Straight", "Taper"};
    return n;
}
std::optional<HoleKind> holeKindNamed(const std::string& text)
{
    const int i = namedIndex(text, holeKindNames());
    if (i < 0) return std::nullopt;
    return HoleKind(i);
}

namespace {

std::unique_ptr<ON_Brep> holeAt(const ON_3dPoint& face, const ON_3dVector& axisIn, double d, double depth, double above, bool taper)
{
    const ON_3dVector ax = unitOr(axisIn, ON_3dVector::ZAxis);
    if (!taper) return cylinder(face - ax * depth, ax, 0.5 * d, depth + above);
    // A countersink: a cone from 1.8 d at the face down to d, then straight.
    const ON_Plane pl(face, ax);
    ON_3dVector side = pl.xaxis;
    ON_Polyline prof;
    auto P = [&](double r, double z) { return face + side * r + ax * z; };
    prof.Append(P(0, above));
    prof.Append(P(0.9 * d, above));
    prof.Append(P(0.9 * d, 0));
    prof.Append(P(0.5 * d, -0.4 * d));
    prof.Append(P(0.5 * d, -depth));
    prof.Append(P(0, -depth));
    ON_PolylineCurve c(prof);
    std::string why;
    auto b = revolveCurve(c, ON_Line(face, face + ax), 2 * ON_PI, 1e-7 * (1 + d), why);
    if (b && b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return b;
}

}  // namespace

std::vector<std::unique_ptr<ON_Brep>> holes(const std::vector<st::PieceShape>& pieces, const std::vector<ON_3dPoint>& points,
                                            const std::vector<ON_3dVector>& normals, const HoleSet& s, const ON_3dVector& up, std::string* why)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const size_t n = pieces.size() + points.size();
    auto sizeAt = [&](size_t i, double fallback) {
        const double a = s.size > 0 ? s.size : fallback;
        if (!(s.sizeTo > 0) || n < 2) return a;
        return a + (s.sizeTo - a) * double(i) / double(n - 1);
    };
    size_t i = 0;
    for (const auto& p : pieces) {
        if (s.kind == HoleKind::Seat) {
            for (auto& b : st::cutterFor(p, s.cut)) out.push_back(std::move(b));
        } else {
            const double d = sizeAt(i, across(p) * std::clamp(s.cut.holeRatio, 0.05, 1.0));
            const ON_3dPoint face = p.frame.origin + p.frame.zaxis * p.top;
            if (auto b = holeAt(face, p.frame.zaxis, d, s.depth + (p.top - p.bottom), s.above, s.kind == HoleKind::Taper)) out.push_back(std::move(b));
        }
        ++i;
    }
    for (size_t k = 0; k < points.size(); ++k, ++i) {
        const ON_3dVector ax = k < normals.size() && normals[k].IsValid() ? normals[k] : up;
        const double d = sizeAt(i, 0);
        if (!(d > 0)) {
            if (why) *why = "Size: the holes' size across.";
            continue;
        }
        if (auto b = holeAt(points[k], ax, d, s.depth, s.above, s.kind == HoleKind::Taper)) out.push_back(std::move(b));
    }
    if (out.empty() && why && why->empty()) *why = "No hole could be made.";
    return out;
}

}  // namespace dn::jewelnodes
