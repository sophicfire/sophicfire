// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SDF objects (docs/commands/sdf.md, batch 23). See Sdf.h.
#include "core/Sdf.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <thread>

#include "core/MeshReduce.h"
#include "core/QuadRemesh.h"
#include "core/SdfSharpen.h"
#include "core/Tr.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

constexpr double kFar = 1e30;
constexpr double kDeg = ON_PI / 180.0;

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

double len2(double x, double y) { return std::sqrt(x * x + y * y); }
double len3(double x, double y, double z) { return std::sqrt(x * x + y * y + z * z); }

// The uniform part of a transform's scale (the cube root of its 3 x 3 determinant's size).
double xformScale(const ON_Xform& x)
{
    const double det = x.m_xform[0][0] * (x.m_xform[1][1] * x.m_xform[2][2] - x.m_xform[1][2] * x.m_xform[2][1]) -
                       x.m_xform[0][1] * (x.m_xform[1][0] * x.m_xform[2][2] - x.m_xform[1][2] * x.m_xform[2][0]) +
                       x.m_xform[0][2] * (x.m_xform[1][0] * x.m_xform[2][1] - x.m_xform[1][1] * x.m_xform[2][0]);
    const double s = std::cbrt(std::abs(det));
    return s > 1e-12 ? s : 1.0;
}

ON_3dPoint apply(const ON_Xform& x, const ON_3dPoint& p)
{
    // Affine only (no division): the transforms here are rotations, moves and scales.
    return ON_3dPoint(x.m_xform[0][0] * p.x + x.m_xform[0][1] * p.y + x.m_xform[0][2] * p.z + x.m_xform[0][3],
                      x.m_xform[1][0] * p.x + x.m_xform[1][1] * p.y + x.m_xform[1][2] * p.z + x.m_xform[1][3],
                      x.m_xform[2][0] * p.x + x.m_xform[2][1] * p.y + x.m_xform[2][2] * p.z + x.m_xform[2][3]);
}

// ---------------------------------------------------------------- shapes, in a part's own space

// Distance from p to segment ab (2D), and whether the horizontal line through p crosses it to the right of p.
double segmentDistance2(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const double ex = b.x - a.x, ey = b.y - a.y;
    const double wx = p.x - a.x, wy = p.y - a.y;
    const double ee = ex * ex + ey * ey;
    double t = ee > 0 ? (wx * ex + wy * ey) / ee : 0;
    t = std::clamp(t, 0.0, 1.0);
    const double dx = wx - ex * t, dy = wy - ey * t;
    return dx * dx + dy * dy;
}

double loopsDistance(const std::vector<std::vector<ON_2dPoint>>& loops, ON_2dPoint p, bool skipAxis)
{
    if (skipAxis && p.x < 1e-12) p.x = 1e-12;  // a point on the axis is inside or outside, never on an edge
    double best = kFar;
    bool inside = false;
    for (const auto& loop : loops) {
        const size_t n = loop.size();
        if (n < 3) continue;
        for (size_t i = 0, j = n - 1; i < n; j = i++) {
            const ON_2dPoint& a = loop[j];
            const ON_2dPoint& b = loop[i];
            // Even-odd: the ray from p towards +x.
            if ((a.y > p.y) != (b.y > p.y)) {
                const double x = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
                if (x > p.x) inside = !inside;
            }
            if (skipAxis && std::abs(a.x) < 1e-12 && std::abs(b.x) < 1e-12) continue;  // the axis is no surface
            best = std::min(best, segmentDistance2(p, a, b));
        }
    }
    if (best >= kFar) return kFar;
    const double d = std::sqrt(best);
    return inside ? -d : d;
}

double boxDistance(const ON_3dPoint& q, double hx, double hy, double hz, double r)
{
    r = std::clamp(r, 0.0, std::min({hx, hy, hz}));
    const double ax = std::abs(q.x) - (hx - r), ay = std::abs(q.y) - (hy - r), az = std::abs(q.z) - (hz - r);
    const double out = len3(std::max(ax, 0.0), std::max(ay, 0.0), std::max(az, 0.0));
    const double in = std::min(std::max({ax, ay, az}), 0.0);
    return out + in - r;
}

double cappedDistance(double u, double w, double r)
{
    // u: the across distance (negative inside), w: the along distance (negative inside); r: the rim's radius.
    const double uu = u + r, ww = w + r;
    return std::min(std::max(uu, ww), 0.0) + len2(std::max(uu, 0.0), std::max(ww, 0.0)) - r;
}

double shapeDistance(const SdfNode& n, const ON_3dPoint& q)
{
    const ON_3dVector& s = n.size;
    switch (n.shape) {
    case SdfShape::Sphere:
        return len3(q.x, q.y, q.z) - std::abs(s.x);
    case SdfShape::Box:
        return boxDistance(q, std::abs(s.x) / 2, std::abs(s.y) / 2, std::abs(s.z) / 2, n.rounding);
    case SdfShape::Cylinder: {
        const double r = std::abs(s.x), h = std::abs(s.z) / 2;
        const double ro = std::clamp(n.rounding, 0.0, std::min(r, h));
        return cappedDistance(len2(q.x, q.y) - r, std::abs(q.z) - h, ro);
    }
    case SdfShape::Capsule: {
        const double r = std::abs(s.x), half = std::max(std::abs(s.z) / 2 - r, 0.0);
        const double z = q.z - std::clamp(q.z, -half, half);
        return len3(q.x, q.y, z) - r;
    }
    case SdfShape::Cone: {
        const double h = std::abs(s.z) / 2;
        const std::vector<std::vector<ON_2dPoint>> loop{
            {ON_2dPoint(0, -h), ON_2dPoint(std::abs(s.x), -h), ON_2dPoint(std::abs(s.y), h), ON_2dPoint(0, h)}};
        return loopsDistance(loop, ON_2dPoint(len2(q.x, q.y), q.z), true);
    }
    case SdfShape::Torus:
        return len2(len2(q.x, q.y) - std::abs(s.x), q.z) - std::abs(s.y);
    case SdfShape::Plane:
        return q.z;
    case SdfShape::Extrude: {
        const double h = std::abs(s.z) / 2;
        const double ro = std::clamp(n.rounding, 0.0, h);
        const double d2 = loopsDistance(n.loops, ON_2dPoint(q.x, q.y), false);
        if (d2 >= kFar) return kFar;
        return cappedDistance(d2, std::abs(q.z - h) - h, ro);
    }
    case SdfShape::Revolve: {
        const double d2 = loopsDistance(n.loops, ON_2dPoint(len2(q.x, q.y), q.z), true);
        return d2;
    }
    case SdfShape::Field: {
        if (!n.field || n.field->count() == 0) return kFar;
        const ScalarGrid& g = *n.field;
        const ON_3dPoint lo = g.origin;
        const ON_3dPoint hi = g.node(g.nx - 1, g.ny - 1, g.nz - 1);
        const ON_3dPoint c(std::clamp(q.x, lo.x, hi.x), std::clamp(q.y, lo.y, hi.y), std::clamp(q.z, lo.z, hi.z));
        // Card SDF-DISP: outside the grid never more than the true distance (the sampled value plus the way out
        // overstated it where the nearest surface is not straight across, and a march stepped through the surface).
        // c is q's nearest point of the box and the surface lies inside the box, so for every surface point s
        // (q - c).(s - c) <= 0 and |q - s|^2 >= |q - c|^2 + |c - s|^2: the distance is at least sqrt(out^2 + v^2).
        const double v = g.sample(c), out = q.DistanceTo(c);
        if (!(out > 0)) return v;
        return v > 0 ? std::sqrt(out * out + v * v) : out;
    }
    case SdfShape::Group:
        break;
    }
    return kFar;
}

// ---------------------------------------------------------------- the tree made ready to work out quickly

struct Compiled {
    const SdfNode* n = nullptr;
    ON_Xform inv;
    double scale = 1;
    std::vector<const SdfModifier*> domain, distance;
    std::vector<Compiled> kids;
    int leaf = -1;         // card 54A: a primitive's number among the visible primitives, in tree order
    bool inexact = false;  // card 54A: its own shape or modifiers are not kept exactly (its result is a band)
    // Card 54A speed: where a point is at least `cullBox`'s distance minus `cullMargin` from it, this part's value is
    // at least that (its distance is true or larger), so a seam that it cannot reach is not worked out (SdfField only).
    bool canCull = false;
    ON_BoundingBox cullBox;
    double cullMargin = 0;
};

// Card 54A: why a node's own shape or modifiers cannot be kept exactly (empty: they can).
std::string inexactShapeWhy(const SdfNode& n)
{
    for (const SdfModifier& m : n.mods) {
        switch (m.kind) {
        case SdfModKind::Repeat:
        case SdfModKind::RadialRepeat:
        case SdfModKind::Mirror:
            break;  // exact copies
        case SdfModKind::Round:
            if (n.shape != SdfShape::Sphere && n.shape != SdfShape::Capsule) return std::string("Round on ") + n.name;
            break;  // a bigger sphere or capsule
        default:
            return std::string(sdfModName(m.kind)) + " on " + n.name;
        }
    }
    switch (n.shape) {
    case SdfShape::Box:
    case SdfShape::Cylinder:
    case SdfShape::Extrude:
        if (n.rounding > 0) return "rounded edges";
        break;
    case SdfShape::Field:
        if (!n.source) return "only the sampled grid (no original object)";
        break;
    default:
        break;
    }
    return {};
}

Compiled compile(const SdfNode& n, int* leaves = nullptr)
{
    Compiled c;
    c.n = &n;
    c.inv = n.xform.Inverse();
    c.scale = xformScale(n.xform);
    for (const SdfModifier& m : n.mods) (sdfModIsDomain(m.kind) ? c.domain : c.distance).push_back(&m);
    if (n.isGroup()) {
        for (const SdfNode& k : n.children)
            if (!k.hidden) c.kids.push_back(compile(k, leaves));
    } else if (leaves) {
        c.leaf = (*leaves)++;
    }
    // Push / emboss / deboss make bands only where they change the value (combineTagged), not here.
    c.inexact = !inexactShapeWhy(n).empty();
    return c;
}

double seamMin(double a, double b, double k, const SdfNode& n)
{
    switch (n.blendStyle) {
    case SdfBlendStyle::Chamfer: return sdfChamferMin(a, b, k);
    case SdfBlendStyle::Stairs: return sdfStairsMin(a, b, k, n.steps);
    default: return sdfSmin(a, b, k);
    }
}

double seamMax(double a, double b, double k, const SdfNode& n)
{
    switch (n.blendStyle) {
    case SdfBlendStyle::Chamfer: return sdfChamferMax(a, b, k);
    case SdfBlendStyle::Stairs: return sdfStairsMax(a, b, k, n.steps);
    default: return sdfSmax(a, b, k);
    }
}

double combine(double acc, double d, const SdfNode& n)
{
    const double k = std::max(n.blend, 0.0);
    switch (n.op) {
    case SdfOp::Union:
        return seamMin(acc, d, k, n);
    case SdfOp::Subtract:
        return seamMax(acc, -d, k, n);
    case SdfOp::Intersect:
        return seamMax(acc, d, k, n);
    case SdfOp::Push: {
        double t = sdfSmax(-d, 0.0, k);
        if (n.depth > 0) t = sdfSmin(t, n.depth, k);
        return acc + std::max(t, 0.0);
    }
    case SdfOp::Emboss:
        return sdfSmin(acc, std::max(d, acc - std::max(n.depth, 0.0)), k);
    case SdfOp::Deboss:
        return sdfSmax(acc, -std::max(d, -acc - std::max(n.depth, 0.0)), k);
    }
    return acc;
}

// The point in a node's own space, its domain modifiers applied (`f` gets Taper's distance factor).
ON_3dPoint foldDomain(const Compiled& c, const ON_3dPoint& parent, double& f)
{
    ON_3dPoint q = apply(c.inv, parent);
    f = 1;
    for (const SdfModifier* m : c.domain) {
        switch (m->kind) {
        case SdfModKind::Twist: {
            const double a = -m->a * kDeg * q.z, cs = std::cos(a), sn = std::sin(a);
            q = ON_3dPoint(cs * q.x - sn * q.y, sn * q.x + cs * q.y, q.z);
            break;
        }
        case SdfModKind::Bend: {
            const double a = m->a * kDeg * q.x, cs = std::cos(a), sn = std::sin(a);
            q = ON_3dPoint(cs * q.x - sn * q.z, q.y, sn * q.x + cs * q.z);
            break;
        }
        case SdfModKind::Taper: {
            const double s = std::max(1.0 + m->a * q.z, 0.05);
            q.x /= s, q.y /= s;
            f *= std::min(s, 1.0);
            break;
        }
        case SdfModKind::Repeat: {
            const int ax = std::clamp(m->axis, 0, 2);
            if (std::abs(m->a) > 1e-12 && m->count > 1) {
                const double k = std::clamp(std::round(q[ax] / m->a), 0.0, double(m->count - 1));
                q[ax] -= m->a * k;
            }
            break;
        }
        case SdfModKind::RadialRepeat: {
            if (m->count > 1) {
                const double sector = 2 * ON_PI / m->count;
                const double ang = std::atan2(q.y, q.x);
                const double k = std::round(ang / sector);
                const double a = -k * sector, cs = std::cos(a), sn = std::sin(a);
                q = ON_3dPoint(cs * q.x - sn * q.y, sn * q.x + cs * q.y, q.z);
            }
            break;
        }
        case SdfModKind::Mirror:
            q[std::clamp(m->axis, 0, 2)] = std::abs(q[std::clamp(m->axis, 0, 2)]);
            break;
        default:
            break;
        }
    }
    return q;
}

// A node's distance modifiers applied to its distance `d` at its own point q.
double distanceMods(const Compiled& c, double d, const ON_3dPoint& q)
{
    for (const SdfModifier* m : c.distance) {
        switch (m->kind) {
        case SdfModKind::Round:
            d -= m->a;
            break;
        case SdfModKind::Shell:
            d = std::abs(d) - std::abs(m->a) / 2;
            break;
        case SdfModKind::Noise: {
            const double b = std::abs(m->b) > 1e-9 ? std::abs(m->b) : 1.0;
            d += m->a * sdfNoise(ON_3dPoint(q.x / b, q.y / b, q.z / b));
            break;
        }
        default:
            break;
        }
    }
    return d;
}

double evalC(const Compiled& c, const ON_3dPoint& parent)
{
    const SdfNode& n = *c.n;
    double f = 1;
    const ON_3dPoint q = foldDomain(c, parent, f);
    double d;
    if (n.isGroup()) {
        d = kFar;
        bool first = true;
        for (const Compiled& k : c.kids) {
            const double dk = evalC(k, q);
            d = first ? dk : combine(d, dk, *k.n);  // the first part of a group always adds
            first = false;
        }
    } else {
        d = shapeDistance(n, q);
    }
    if (d >= kFar) return kFar;
    return distanceMods(c, d, q) * f * c.scale;
}

// ---------------------------------------------------------------- card 54A: who owns each point

using LeafDistances = std::vector<std::function<double(const ON_3dPoint&)>>;

// One seam's tag: the value as `combine` gives it, and which side owns it (or a band, where the seam's shape is not
// either side's: the round seam where |a - b| < k, the chamfer or stairs where they cut below min / above max, a push,
// emboss or deboss where it changes the value).
constexpr double kBandHair = 1e-13;

SdfTag combineTagged(const SdfTag& acc, const SdfTag& x, const SdfNode& n)
{
    const double v = combine(acc.d, x.d, n);
    const double k = std::max(n.blend, 0.0);
    switch (n.op) {
    case SdfOp::Union:
    case SdfOp::Subtract:
    case SdfOp::Intersect: {
        const bool isMin = n.op == SdfOp::Union;
        const double a = acc.d, b = n.op == SdfOp::Subtract ? -x.d : x.d;
        const double m = isMin ? std::min(a, b) : std::max(a, b);
        bool band = false;
        // The band's border is widened by a hair (kBandHair of k): where a part only touches it along a line (a ball as
        // wide as the blend on an edge), the part keeps no sliver too thin to mesh.
        if (k > 0) band = n.blendStyle == SdfBlendStyle::Round ? std::abs(a - b) < k * (1 + kBandHair) : v != m;
        if (band) return {v, -1, true};
        const bool accWins = isMin ? a <= b : a >= b;
        return accWins ? SdfTag{v, acc.leaf, acc.band} : SdfTag{v, x.leaf, x.band};
    }
    default:
        if (v == acc.d) return {v, acc.leaf, acc.band};
        return {v, -1, true};
    }
}

// How far a point is from a box (0 inside).
double boxGap(const ON_BoundingBox& b, const ON_3dPoint& p)
{
    const double dx = std::max({b.m_min.x - p.x, 0.0, p.x - b.m_max.x});
    const double dy = std::max({b.m_min.y - p.y, 0.0, p.y - b.m_max.y});
    const double dz = std::max({b.m_min.z - p.z, 0.0, p.z - b.m_max.z});
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Whether kid k cannot change `acc` at this point: its value is at least `low`, and the seam's result is then exactly
// acc (a round seam or none: |a - b| >= k leaves min / max untouched).
bool cannotReach(const Compiled& k, const SdfTag& acc, const ON_3dPoint& q)
{
    if (!k.canCull) return false;
    const SdfNode& n = *k.n;
    if (n.blend > 0 && n.blendStyle != SdfBlendStyle::Round) return false;
    const double low = boxGap(k.cullBox, q) - k.cullMargin;
    if (low <= 0) return false;
    const double kk = std::max(n.blend, 0.0) * (1 + kBandHair);
    switch (n.op) {
    case SdfOp::Union: return low >= acc.d + kk;
    case SdfOp::Subtract: return low >= kk - acc.d;
    default: return false;
    }
}

SdfTag evalTagged(const Compiled& c, const ON_3dPoint& parent, const LeafDistances* own)
{
    const SdfNode& n = *c.n;
    double f = 1;
    const ON_3dPoint q = foldDomain(c, parent, f);
    SdfTag t{kFar, -1, false};
    if (n.isGroup()) {
        bool first = true;
        for (const Compiled& k : c.kids) {
            if (!first && cannotReach(k, t, q)) continue;
            const SdfTag tk = evalTagged(k, q, own);
            t = first ? tk : combineTagged(t, tk, *k.n);
            first = false;
        }
    } else {
        const bool other = own && c.leaf >= 0 && size_t(c.leaf) < own->size() && (*own)[size_t(c.leaf)];
        t = {other ? (*own)[size_t(c.leaf)](q) : shapeDistance(n, q), c.leaf, false};
    }
    if (t.d >= kFar) return {kFar, -1, false};
    t.d = distanceMods(c, t.d, q) * f * c.scale;
    if (c.inexact) t.band = true;
    return t;
}

// ---------------------------------------------------------------- bounds

struct Bounds {
    ON_BoundingBox box;  // may be unset
    bool endless = false;
};

ON_BoundingBox boxOf(double x0, double y0, double z0, double x1, double y1, double z1)
{
    return ON_BoundingBox(ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y1, z1));
}

ON_BoundingBox transformed(const ON_BoundingBox& b, const ON_Xform& x)
{
    if (!b.IsValid()) return b;
    ON_BoundingBox out;
    for (int i = 0; i < 8; ++i) out.Set(apply(x, b.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1)), true);
    return out;
}

void grow(ON_BoundingBox& b, double by)
{
    if (!b.IsValid() || by <= 0) return;
    b.m_min -= ON_3dVector(by, by, by);
    b.m_max += ON_3dVector(by, by, by);
}

double xyReach(const ON_BoundingBox& b)
{
    double r = 0;
    for (int i = 0; i < 4; ++i) r = std::max(r, len2(i & 1 ? b.m_max.x : b.m_min.x, i & 2 ? b.m_max.y : b.m_min.y));
    return r;
}

Bounds boundsOf(const SdfNode& n)
{
    Bounds b;
    const ON_3dVector& s = n.size;
    switch (n.shape) {
    case SdfShape::Sphere: {
        const double r = std::abs(s.x);
        b.box = boxOf(-r, -r, -r, r, r, r);
        break;
    }
    case SdfShape::Box:
        b.box = boxOf(-std::abs(s.x) / 2, -std::abs(s.y) / 2, -std::abs(s.z) / 2, std::abs(s.x) / 2, std::abs(s.y) / 2, std::abs(s.z) / 2);
        break;
    case SdfShape::Cylinder:
    case SdfShape::Capsule: {
        const double r = std::abs(s.x), h = std::max(std::abs(s.z) / 2, n.shape == SdfShape::Capsule ? r : 0.0);
        b.box = boxOf(-r, -r, -h, r, r, h);
        break;
    }
    case SdfShape::Cone: {
        const double r = std::max(std::abs(s.x), std::abs(s.y)), h = std::abs(s.z) / 2;
        b.box = boxOf(-r, -r, -h, r, r, h);
        break;
    }
    case SdfShape::Torus: {
        const double r = std::abs(s.x) + std::abs(s.y), t = std::abs(s.y);
        b.box = boxOf(-r, -r, -t, r, r, t);
        break;
    }
    case SdfShape::Plane:
        b.endless = true;
        break;
    case SdfShape::Extrude: {
        ON_BoundingBox xy;
        for (const auto& l : n.loops)
            for (const ON_2dPoint& p : l) xy.Set(ON_3dPoint(p.x, p.y, 0), true);
        if (xy.IsValid()) b.box = boxOf(xy.m_min.x, xy.m_min.y, 0, xy.m_max.x, xy.m_max.y, std::abs(s.z));
        break;
    }
    case SdfShape::Revolve: {
        double r = 0, z0 = kFar, z1 = -kFar;
        for (const auto& l : n.loops)
            for (const ON_2dPoint& p : l) r = std::max(r, std::abs(p.x)), z0 = std::min(z0, p.y), z1 = std::max(z1, p.y);
        if (z1 >= z0) b.box = boxOf(-r, -r, z0, r, r, z1);
        break;
    }
    case SdfShape::Field:
        if (n.field && n.field->count()) {
            const ScalarGrid& g = *n.field;
            b.box = ON_BoundingBox(g.origin, g.node(g.nx - 1, g.ny - 1, g.nz - 1));
            // only the inside matters: the grid's own box is a safe bound
        }
        break;
    case SdfShape::Group: {
        bool first = true;
        for (const SdfNode& k : n.children) {
            if (k.hidden) continue;
            Bounds kb = boundsOf(k);
            const SdfOp op = first ? SdfOp::Union : k.op;
            first = false;
            grow(kb.box, std::max(k.blend, 0.0) * 0.5);
            switch (op) {
            case SdfOp::Union:
            case SdfOp::Emboss:
                if (op == SdfOp::Emboss) grow(kb.box, std::max(k.depth, 0.0));
                if (kb.box.IsValid()) b.box.Union(kb.box);
                b.endless = b.endless || kb.endless;
                break;
            case SdfOp::Intersect:
                if (kb.endless && !kb.box.IsValid()) break;
                if (b.endless && !b.box.IsValid()) b.box = kb.box;
                else if (b.box.IsValid() && kb.box.IsValid()) {
                    ON_BoundingBox i;
                    if (!i.Intersection(b.box, kb.box)) i = ON_BoundingBox();
                    b.box = i;
                }
                b.endless = false;
                break;
            default:
                break;  // subtract, push and deboss only take away
            }
        }
        break;
    }
    }
    // Modifiers, in the order they act.
    std::vector<const SdfModifier*> order;
    for (const SdfModifier& m : n.mods)
        if (sdfModIsDomain(m.kind)) order.push_back(&m);
    for (const SdfModifier& m : n.mods)
        if (!sdfModIsDomain(m.kind)) order.push_back(&m);
    for (const SdfModifier* m : order) {
        if (!b.box.IsValid()) break;
        switch (m->kind) {
        case SdfModKind::Mirror: {
            const int ax = std::clamp(m->axis, 0, 2);
            const double r = std::max(std::abs(b.box.m_min[ax]), std::abs(b.box.m_max[ax]));
            b.box.m_min[ax] = -r, b.box.m_max[ax] = r;
            break;
        }
        case SdfModKind::Repeat: {
            const int ax = std::clamp(m->axis, 0, 2);
            const double span = m->a * std::max(m->count - 1, 0);
            if (span > 0) b.box.m_max[ax] += span;
            else b.box.m_min[ax] += span;
            break;
        }
        case SdfModKind::RadialRepeat:
        case SdfModKind::Twist: {
            const double r = xyReach(b.box);
            b.box.m_min.x = b.box.m_min.y = -r, b.box.m_max.x = b.box.m_max.y = r;
            break;
        }
        case SdfModKind::Bend: {
            double r = 0;
            for (int i = 0; i < 8; ++i) r = std::max(r, ON_3dVector(b.box.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1)).Length());
            b.box = boxOf(-r, b.box.m_min.y, -r, r, b.box.m_max.y, r);
            break;
        }
        case SdfModKind::Taper: {
            const double f = std::max({std::abs(1 + m->a * b.box.m_min.z), std::abs(1 + m->a * b.box.m_max.z), 1.0});
            const double r = xyReach(b.box) * f;
            b.box.m_min.x = std::min(b.box.m_min.x * f, -r), b.box.m_max.x = std::max(b.box.m_max.x * f, r);
            b.box.m_min.y = std::min(b.box.m_min.y * f, -r), b.box.m_max.y = std::max(b.box.m_max.y * f, r);
            break;
        }
        case SdfModKind::Round:
            grow(b.box, std::max(m->a, 0.0));
            break;
        case SdfModKind::Shell:
            grow(b.box, std::abs(m->a) / 2);
            break;
        case SdfModKind::Noise:
            grow(b.box, std::abs(m->a));
            break;
        }
    }
    b.box = transformed(b.box, n.xform);
    return b;
}

// ---------------------------------------------------------------- threads

void parallelFor(size_t count, int threads, const std::function<void(size_t, size_t)>& work)
{
    int n = threads > 0 ? threads : int(std::max(1u, std::thread::hardware_concurrency()));
    n = int(std::min<size_t>(size_t(n), std::max<size_t>(1, count / 64)));
    if (n <= 1) {
        work(0, count);
        return;
    }
    std::vector<std::thread> pool;
    const size_t chunk = (count + size_t(n) - 1) / size_t(n);
    for (int t = 0; t < n; ++t) {
        const size_t a = size_t(t) * chunk, b = std::min(count, a + chunk);
        if (a < b) pool.emplace_back(work, a, b);
    }
    for (auto& th : pool) th.join();
}

ON_3dVector gradientAt(const Compiled& c, const ON_3dPoint& p, double e)
{
    const double dx = evalC(c, p + ON_3dVector(e, 0, 0)) - evalC(c, p - ON_3dVector(e, 0, 0));
    const double dy = evalC(c, p + ON_3dVector(0, e, 0)) - evalC(c, p - ON_3dVector(0, e, 0));
    const double dz = evalC(c, p + ON_3dVector(0, 0, e)) - evalC(c, p - ON_3dVector(0, 0, e));
    return ON_3dVector(dx, dy, dz) / (2 * e);
}

// ---------------------------------------------------------------- only the parts near a point (roadmap 15, item 2)
//
// An object of many parts was worked out part by part at every point: a hundred parts, a hundred distances a point,
// and more than a second for each part added. Here the box is cut into blocks and each block keeps the parts that can
// change the value somewhere inside it; the others are left out there. The value is the very same number, not a near
// one. A part is left out only where its seam gives back exactly what came before: a round seam (or none) leaves
// min / max untouched where the two values differ by the blend or more. That holds through a whole block when it holds
// at the block's middle with room for how far both values can change on the way to a corner, and the shapes and seams
// taken here change no faster than the distance moved (true distances, min / max and the round seam of such).

bool uniformScale(const ON_Xform& x);  // below

// A seam that is min / max, sharp or round.
bool plainSeam(const SdfNode& n)
{
    if (n.op != SdfOp::Union && n.op != SdfOp::Subtract && n.op != SdfOp::Intersect) return false;
    return !(n.blend > 0) || n.blendStyle == SdfBlendStyle::Round;
}

// Whether a node's value changes no faster than the distance moved. Not taken: a sampled part (its values are what a
// grid holds), an uneven scale, twist / bend / taper / repeat (the folded space jumps or stretches), noise, and the
// seams that are not min / max (chamfer, stairs, push, emboss, deboss).
bool slowAsDistance(const Compiled& c)
{
    const SdfNode& n = *c.n;
    if (!uniformScale(n.xform)) return false;
    for (const SdfModifier* m : c.domain)
        if (m->kind != SdfModKind::Mirror) return false;
    for (const SdfModifier* m : c.distance)
        if (m->kind != SdfModKind::Round && m->kind != SdfModKind::Shell) return false;
    if (!n.isGroup()) return n.shape != SdfShape::Field;
    bool first = true;
    for (const Compiled& k : c.kids) {
        if (!slowAsDistance(k)) return false;
        if (!first && !plainSeam(*k.n)) return false;
        first = false;
    }
    return true;
}

struct NearParts {
    // A block and, where the surface may pass, its 4 x 4 x 4 cells, each with the root's kids worked out there in the
    // tree's order. The first of a list stands for everything before it: either the tree's first kid, or a kid whose
    // seam gives back its own value through the whole block (all before it are further by the blend or more). The
    // smaller the piece of space, the fewer parts it needs: a seam of blend k ties a part to those before it wherever
    // they come within k plus the piece's size of each other.
    struct Cells {
        std::array<uint16_t, 65> start{};  // cell x + 4 (y + 4 z): items[start[c]] .. items[start[c + 1]]
        std::vector<uint32_t> items;
        // A cell the surface passes that still needs many parts (a coarse grid over parts that lie close together):
        // its own 4 x 4 x 4 pieces.
        std::unique_ptr<std::array<std::unique_ptr<Cells>, 64>> finer;
    };
    struct Block {
        std::vector<uint32_t> kids;
        std::unique_ptr<Cells> cells;
        float middle = 0;  // the tree's value at the block's middle
        bool far = false;  // no surface within `reach` of the block: every point in it has the middle's sign
    };
    const Compiled* c = nullptr;
    ON_3dPoint origin = ON_3dPoint::Origin;
    double size = 0;  // a block's edge
    size_t bx = 0, by = 0, bz = 0;
    std::vector<Block> blocks;
    size_t kept = 0, lists = 0;  // all the lists' lengths together, and how many lists (the halves where there are)
    bool on() const { return c && !blocks.empty(); }
    double partsPerList() const { return on() && lists ? double(kept) / double(lists) : double(c ? c->kids.size() : 0); }
    const Block* blockAt(const ON_3dPoint& p, double* fx = nullptr, double* fy = nullptr, double* fz = nullptr) const
    {
        const double x = (p.x - origin.x) / size, y = (p.y - origin.y) / size, z = (p.z - origin.z) / size;
        if (!(x >= 0 && y >= 0 && z >= 0 && x < double(bx) && y < double(by) && z < double(bz))) return nullptr;
        const size_t i = size_t(x), j = size_t(y), k = size_t(z);
        if (fx) *fx = x - double(i), *fy = y - double(j), *fz = z - double(k);
        return &blocks[i + bx * (j + by * k)];
    }
    // The tree's value at p: evalC(*c, p), the same number.
    double at(const ON_3dPoint& p) const
    {
        if (!on()) return evalC(*c, p);
        double fx = 0, fy = 0, fz = 0;
        const Block* b = blockAt(p, &fx, &fy, &fz);
        if (!b) return evalC(*c, p);
        const uint32_t* from = b->kids.data();
        size_t fromCount = b->kids.size();
        if (b->cells) {
            const Cells* cells = b->cells.get();
            const auto pick = [](double& f) {  // which of four along one side, and where in it (0..1)
                f *= 4;
                const size_t i = std::min(size_t(f), size_t(3));
                f -= double(i);
                return i;
            };
            const size_t ix = pick(fx), iy = pick(fy), iz = pick(fz);
            size_t cell = ix + 4 * (iy + 4 * iz);
            if (cells->finer && (*cells->finer)[cell]) {
                cells = (*cells->finer)[cell].get();
                const size_t jx = pick(fx), jy = pick(fy), jz = pick(fz);
                cell = jx + 4 * (jy + 4 * jz);
            }
            from = cells->items.data() + cells->start[cell];
            fromCount = size_t(cells->start[cell + 1] - cells->start[cell]);
        }
        // As evalC for the root, whose own space is the parent's (nearParts takes no other root).
        double d = kFar;
        bool first = true;
        for (size_t a = 0; a < fromCount; ++a) {
            const uint32_t i = from[a];
            const Compiled& k = c->kids[i];
            const double dk = evalC(k, p);
            d = first ? dk : combine(d, dk, *k.n);
            first = false;
        }
        if (d >= kFar) return kFar;
        return distanceMods(*c, d, p) * 1.0 * c->scale;
    }
    ON_3dVector gradient(const ON_3dPoint& p, double e) const
    {
        const double dx = at(p + ON_3dVector(e, 0, 0)) - at(p - ON_3dVector(e, 0, 0));
        const double dy = at(p + ON_3dVector(0, e, 0)) - at(p - ON_3dVector(0, e, 0));
        const double dz = at(p + ON_3dVector(0, 0, e)) - at(p - ON_3dVector(0, 0, e));
        return ON_3dVector(dx, dy, dz) / (2 * e);
    }
};

std::atomic<bool>& nearPartsOn()
{
    static std::atomic<bool> on{[] {
        const char* e = std::getenv("DNURBS_SDF_NEARPARTS");
        return !(e && e[0] == '0');
    }()};
    return on;
}

// The parts each block of `box` needs (blocks of `size`). `reach`: the points that will be asked lie within this of the
// surface (the cells the surface crosses and their neighbours: two cells for the meshing); the blocks the surface can
// come that near are cut into their 4 x 4 x 4 cells, the others are marked far (negative: no cells, none marked: points
// anywhere). `crowded`: a cell the surface passes that needs more parts than this is cut into pieces of its own (0:
// never; cutting costs some thirty values a part of the cell's list, so it pays where a cell is asked often and its
// list is long). Off (every part everywhere, as before) when the tree is not one this can be proved for, or has few
// parts. DNURBS_SDF_NEARPARTS=0 or sdfSetNearParts(false) switches it off (to compare).
NearParts nearParts(const Compiled& c, const ON_BoundingBox& box, double size, int threads, double reach = -1, size_t crowded = 0)
{
    NearParts np;
    np.c = &c;
    const SdfNode& n = *c.n;
    const size_t count = c.kids.size();
    if (!nearPartsOn() || !n.isGroup() || count < 6 || !c.domain.empty() || !n.xform.IsIdentity() || !box.IsValid() || !(size > 0)) return np;
    // can[i]: part i's own value and the value of all before it change no faster than the distance, and its seam is
    // min / max: it may be left out where it does not reach, and stand for all before it where it alone counts.
    std::vector<char> can(count, 0);
    bool before = true;
    size_t cans = 0;
    for (size_t i = 0; i < count; ++i) {
        const bool slow = slowAsDistance(c.kids[i]), seam = i == 0 || plainSeam(*c.kids[i].n);
        can[i] = i > 0 && before && slow && seam;
        cans += can[i] ? 1 : 0;
        before = before && slow && seam;
    }
    if (cans < 4) return np;
    // The whole tree's value changes no faster than the distance: blocks far from the surface can be told.
    bool wholeSlow = before;
    for (const SdfModifier* m : c.distance) wholeSlow = wholeSlow && (m->kind == SdfModKind::Round || m->kind == SdfModKind::Shell);
    const ON_3dVector ext = box.m_max - box.m_min;
    const auto blocksAlong = [](double length, double s) { return size_t(std::max(1.0, std::ceil(length / s))); };
    // Large blocks first (4 x 4 x 4 blocks), so each block looks only at its large block's parts.
    const double large = 4 * size;
    const size_t lx = blocksAlong(ext.x, large), ly = blocksAlong(ext.y, large), lz = blocksAlong(ext.z, large);
    np.bx = blocksAlong(ext.x, size), np.by = blocksAlong(ext.y, size), np.bz = blocksAlong(ext.z, size);
    if (np.bx * np.by * np.bz > 4'000'000) return np;
    np.origin = box.m_min;
    np.size = size;
    // Which of `from` a block with this middle and half diagonal needs; returns the tree's value before the root's own
    // modifiers at the middle. The value before each part is the whole tree's there: the parts not in `from` change
    // nothing in the block this one lies in, and its first stands for all before it.
    const auto needed = [&](const ON_3dPoint& mid, double r, const uint32_t* from, size_t fromCount, std::vector<uint32_t>& list) {
        double d = kFar;
        for (size_t a = 0; a < fromCount; ++a) {
            const uint32_t i = from ? from[a] : uint32_t(a);
            const Compiled& k = c.kids[i];
            const double dk = evalC(k, mid);
            bool keep = true;
            if (a > 0 && can[i] && dk < kFar && d < kFar) {
                const double blend = std::max(k.n->blend, 0.0);
                const double room = 2 * r + blend + 1e-9 * (std::abs(d) + std::abs(dk) + blend + r);
                switch (k.n->op) {
                case SdfOp::Union:  // min(acc, d): acc where d is larger by the blend, d where acc is
                    keep = !(dk - d >= room);
                    if (d - dk >= room) list.clear();
                    break;
                case SdfOp::Subtract:  // max(acc, -d)
                    keep = !(dk + d >= room);
                    break;
                case SdfOp::Intersect:  // max(acc, d)
                    keep = !(d - dk >= room);
                    if (dk - d >= room) list.clear();
                    break;
                default: break;
                }
            }
            if (keep) list.push_back(i);
            d = a == 0 ? dk : combine(d, dk, *k.n);
        }
        return d;
    };
    const double halfDiagonal = 0.5 * std::sqrt(3.0) * (1 + 1e-6);
    std::vector<std::vector<uint32_t>> coarse(lx * ly * lz);
    parallelFor(coarse.size(), threads, [&](size_t b0, size_t b1) {
        for (size_t b = b0; b < b1; ++b) {
            const size_t i = b % lx, j = (b / lx) % ly, k = b / (lx * ly);
            needed(np.origin + ON_3dVector((double(i) + 0.5) * large, (double(j) + 0.5) * large, (double(k) + 0.5) * large), halfDiagonal * large, nullptr, count,
                   coarse[b]);
        }
    });
    np.blocks.resize(np.bx * np.by * np.bz);
    std::atomic<size_t> kept{0}, lists{0};
    // A cube (middle, edge, half diagonal) cut into 4 x 4 x 4: the eight halves first, each with what it needs of
    // `from`, then each half's eight cells. `values`: the tree's value at each cell's middle. Null when the lists
    // together are longer than the index holds.
    const auto cut = [&](const ON_3dPoint& mid, double edge, double r, const uint32_t* from, size_t fromCount, std::array<double, 64>& values, std::vector<uint32_t>& half,
                         std::vector<uint32_t>& cell) -> std::unique_ptr<NearParts::Cells> {
        std::array<std::vector<uint32_t>, 64> byCell;
        for (int h = 0; h < 8; ++h) {
            const int hx = h & 1, hy = (h >> 1) & 1, hz = (h >> 2) & 1;
            const ON_3dPoint halfMid = mid + ON_3dVector((hx ? 0.25 : -0.25) * edge, (hy ? 0.25 : -0.25) * edge, (hz ? 0.25 : -0.25) * edge);
            half.clear();
            needed(halfMid, 0.5 * r, from, fromCount, half);
            for (int q = 0; q < 8; ++q) {
                const int qx = q & 1, qy = (q >> 1) & 1, qz = (q >> 2) & 1;
                const ON_3dPoint cellMid = halfMid + ON_3dVector((qx ? 0.125 : -0.125) * edge, (qy ? 0.125 : -0.125) * edge, (qz ? 0.125 : -0.125) * edge);
                cell.clear();
                const double d = needed(cellMid, 0.25 * r, half.data(), half.size(), cell);
                const size_t at = size_t((2 * hx + qx) + 4 * ((2 * hy + qy) + 4 * (2 * hz + qz)));
                values[at] = d >= kFar ? kFar : distanceMods(c, d, cellMid) * 1.0 * c.scale;
                byCell[at] = cell;
            }
        }
        size_t total = 0;
        for (const auto& l : byCell) total += l.size();
        if (total > 60000) return nullptr;
        auto cells = std::make_unique<NearParts::Cells>();
        cells->items.reserve(total);
        for (size_t q = 0; q < 64; ++q) {
            cells->start[q] = uint16_t(cells->items.size());
            cells->items.insert(cells->items.end(), byCell[q].begin(), byCell[q].end());
        }
        cells->start[64] = uint16_t(cells->items.size());
        return cells;
    };
    parallelFor(np.blocks.size(), threads, [&](size_t b0, size_t b1) {
        size_t mine = 0, mineLists = 0;
        std::vector<uint32_t> half, cell;
        std::array<double, 64> values{}, finerValues{};
        for (size_t b = b0; b < b1; ++b) {
            const size_t i = b % np.bx, j = (b / np.bx) % np.by, k = b / (np.bx * np.by);
            const std::vector<uint32_t>& from = coarse[std::min(i / 4, lx - 1) + lx * (std::min(j / 4, ly - 1) + ly * std::min(k / 4, lz - 1))];
            NearParts::Block& block = np.blocks[b];
            const ON_3dPoint mid = np.origin + ON_3dVector((double(i) + 0.5) * size, (double(j) + 0.5) * size, (double(k) + 0.5) * size);
            const double r = halfDiagonal * size;
            const double d = needed(mid, r, from.data(), from.size(), block.kids);
            const double value = d >= kFar ? kFar : distanceMods(c, d, mid) * 1.0 * c.scale;
            block.middle = float(value);
            block.far = wholeSlow && reach >= 0 && value < kFar && std::abs(value) > r + reach + 1e-6 * (std::abs(value) + r);
            // The surface may pass: the block's cells.
            if (reach >= 0 && !block.far && block.kids.size() > 2) block.cells = cut(mid, size, r, block.kids.data(), block.kids.size(), values, half, cell);
            if (!block.cells) {
                mine += block.kids.size(), ++mineLists;
                continue;
            }
            NearParts::Cells& cells = *block.cells;
            for (size_t q = 0; q < 64; ++q) {
                const size_t length = size_t(cells.start[q + 1] - cells.start[q]);
                // The surface passes this cell and it still needs many parts: its own pieces.
                if (wholeSlow && crowded > 0 && length > crowded && std::abs(values[q]) <= 0.25 * r) {
                    const ON_3dPoint cellMid = mid + ON_3dVector((double(q % 4) - 1.5) * 0.25 * size, (double((q / 4) % 4) - 1.5) * 0.25 * size, (double(q / 16) - 1.5) * 0.25 * size);
                    auto finer = cut(cellMid, 0.25 * size, 0.25 * r, cells.items.data() + cells.start[q], length, finerValues, half, cell);
                    if (finer) {
                        if (!cells.finer) cells.finer = std::make_unique<std::array<std::unique_ptr<NearParts::Cells>, 64>>();
                        mine += finer->items.size(), mineLists += 64;
                        (*cells.finer)[q] = std::move(finer);
                        continue;
                    }
                }
                mine += length, ++mineLists;
            }
        }
        kept += mine, lists += mineLists;
    });
    np.kept = kept, np.lists = lists;
    return np;
}

// ---------------------------------------------------------------- dual contouring

// The eigenvalues and unit eigenvectors (columns of v) of a symmetric 3x3 matrix, by Jacobi rotations.
void symmetricEigen(double a[3][3], double w[3], double v[3][3])
{
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) v[i][j] = i == j ? 1 : 0;
    for (int sweep = 0; sweep < 12; ++sweep) {
        const double off = a[0][1] * a[0][1] + a[0][2] * a[0][2] + a[1][2] * a[1][2];
        if (off < 1e-24) break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                if (std::abs(a[p][q]) < 1e-30) continue;
                const double theta = (a[q][q] - a[p][p]) / (2 * a[p][q]);
                const double t = (theta >= 0 ? 1 : -1) / (std::abs(theta) + std::sqrt(theta * theta + 1));
                const double cs = 1 / std::sqrt(t * t + 1), sn = t * cs;
                for (int k = 0; k < 3; ++k) {
                    const double akp = a[k][p], akq = a[k][q];
                    a[k][p] = cs * akp - sn * akq, a[k][q] = sn * akp + cs * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double apk = a[p][k], aqk = a[q][k];
                    a[p][k] = cs * apk - sn * aqk, a[q][k] = sn * apk + cs * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double vkp = v[k][p], vkq = v[k][q];
                    v[k][p] = cs * vkp - sn * vkq, v[k][q] = sn * vkp + cs * vkq;
                }
            }
    }
    for (int i = 0; i < 3; ++i) w[i] = a[i][i];
}

// 修正 2026-11-19 (user: SDF objects looked ragged, saw-toothed edges like broken faces): dual contouring, from the
// public description by Ju, Losasso, Schaefer and Warren (2002), written here on our own. Each grid cube the surface
// passes through gets one point: where the tangent planes at the crossings on its edges (each crossing found along its
// grid edge, its plane from the field's gradient) come nearest, least squares with the small directions left out (so on
// a flat side the point only moves onto the plane, on an edge onto the line). Flat sides stay flat and sharp edges and
// corners come out straight, with far fewer triangles than the six tetrahedra per cube. Each grid edge the surface
// crosses gives a quad joining the four cubes round it (two triangles). Empty when it cannot (the caller falls back).
template <class Eval>
ON_Mesh dualContourWith(const ScalarGrid& g, const Eval& evalF, int threads, bool sharpen = false)
{
    auto gradF = [&](const ON_3dPoint& p, double e) {
        return ON_3dVector(evalF(p + ON_3dVector(e, 0, 0)) - evalF(p - ON_3dVector(e, 0, 0)),
                           evalF(p + ON_3dVector(0, e, 0)) - evalF(p - ON_3dVector(0, e, 0)),
                           evalF(p + ON_3dVector(0, 0, e)) - evalF(p - ON_3dVector(0, 0, e))) /
               (2 * e);
    };
    const size_t nx = g.nx, ny = g.ny, nz = g.nz;
    if (nx < 3 || ny < 3 || nz < 3) return {};
    const size_t cx = nx - 1, cy = ny - 1, cz = nz - 1;
    auto val = [&](size_t i, size_t j, size_t k) { return double(g.v[g.at(i, j, k)]); };  // inside positive
    auto border = [&](size_t i, size_t j, size_t k) { return i == 0 || j == 0 || k == 0 || i + 1 == nx || j + 1 == ny || k + 1 == nz; };
    auto cellOf = [&](size_t i, size_t j, size_t k) { return i + cx * (j + cy * k); };
    // A cube's corners are numbered by bits (x 1, y 2, z 4); its edges:
    static const int kEdges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    // The edge along `axis` whose corners have bit u = ub and bit w = wb (u, w the other two axes in turn).
    int edgeAt[3][2][2];
    for (int axis = 0; axis < 3; ++axis) {
        const int u = (axis + 1) % 3, w = (axis + 2) % 3;
        for (int ub = 0; ub < 2; ++ub)
            for (int wb = 0; wb < 2; ++wb) {
                const int c0 = (ub << u) | (wb << w);
                for (int e = 0; e < 12; ++e)
                    if (kEdges[e][0] == c0 && kEdges[e][1] == (c0 | (1 << axis))) edgeAt[axis][ub][wb] = e;
            }
    }
    // The cubes the surface passes through.
    std::vector<size_t> cells;
    std::vector<int> slotOf(cx * cy * cz, -1);
    for (size_t k = 0; k < cz; ++k)
        for (size_t j = 0; j < cy; ++j)
            for (size_t i = 0; i < cx; ++i) {
                int in = 0;
                bool unknown = false;  // card 54A: nodes left out (NaN) leave their cubes out
                for (int q = 0; q < 8; ++q) {
                    const double v = val(i + (q & 1), j + ((q >> 1) & 1), k + ((q >> 2) & 1));
                    unknown = unknown || std::isnan(v);
                    in += v > 0;
                }
                if (unknown || in == 0 || in == 8) continue;
                slotOf[cellOf(i, j, k)] = int(cells.size());
                cells.push_back(cellOf(i, j, k));
            }
    if (cells.empty()) return {};
    // Per cube: which piece of the surface each crossed edge belongs to (a cube the surface passes through twice gets a
    // point for each piece, so no edge of the mesh has more than two faces), and the pieces' points.
    struct Cell {
        std::array<signed char, 12> piece;
        unsigned char saddles = 0, middleIn = 0;  // per side (2 * axis + side): crossed four times; its middle taken as inside
        int pieces = 0;
        std::array<ON_3dPoint, 4> point;
        // Card 77L: where the piece's planes meet, in the cube or up to a cell outside (0: no sharp edge).
        std::array<signed char, 4> sharpRank{0, 0, 0, 0};
        std::array<ON_3dPoint, 4> sharpAt;
    };
    std::vector<Cell> info(cells.size());
    // Card 77L: the planes read close by when sharp edges are wanted (a step reaching over a nearby edge mixes the two
    // sides' normals, and the point lands beside the edge).
    const double e = g.h * (sharpen ? 0.002 : 0.05);
    struct Corners {
        size_t i, j, k;
        ON_3dPoint at[8];
        double v[8];
        bool crossed[12];
        bool edgeOfGrid = false;
    };
    auto cornersOf = [&](size_t n) {
        Corners c;
        const size_t id = cells[n];
        c.i = id % cx, c.j = (id / cx) % cy, c.k = id / (cx * cy);
        for (int q = 0; q < 8; ++q) {
            const size_t a = c.i + (q & 1), b = c.j + ((q >> 1) & 1), d = c.k + ((q >> 2) & 1);
            c.at[q] = g.node(a, b, d);
            c.v[q] = val(a, b, d);
            c.edgeOfGrid = c.edgeOfGrid || border(a, b, d);
        }
        for (int ed = 0; ed < 12; ++ed) c.crossed[ed] = (c.v[kEdges[ed][0]] > 0) != (c.v[kEdges[ed][1]] > 0);
        return c;
    };
    // Each side of a cube: its corners in turn, and the edge from each to the next.
    struct Side {
        int corner[4], edge[4];
    } sides[6];
    for (int axis = 0; axis < 3; ++axis)
        for (int side = 0; side < 2; ++side) {
            const int u = (axis + 1) % 3, w = (axis + 2) % 3;
            Side& S = sides[2 * axis + side];
            const int fc[4] = {(side << axis), (side << axis) | (1 << u), (side << axis) | (1 << u) | (1 << w), (side << axis) | (1 << w)};
            for (int r = 0; r < 4; ++r) {
                S.corner[r] = fc[r];
                const int c0 = fc[r], c1 = fc[(r + 1) % 4];
                for (int ed = 0; ed < 12; ++ed)
                    if ((kEdges[ed][0] == c0 && kEdges[ed][1] == c1) || (kEdges[ed][0] == c1 && kEdges[ed][1] == c0)) S.edge[r] = ed;
            }
        }
    // Pieces: crossed edges joined across each of the six faces. A face crossed four times (a saddle) is decided by the
    // field at its middle, the same way from both cubes that share it.
    auto findPieces = [&](Cell& cell, const double* cv, const bool* crossed) {
        int parent[12];
        for (int ed = 0; ed < 12; ++ed) parent[ed] = ed;
        auto root = [&](int x) {
            while (parent[x] != x) x = parent[x] = parent[parent[x]];
            return x;
        };
        auto join = [&](int x, int y) { parent[root(x)] = root(y); };
        for (int f = 0; f < 6; ++f) {
            const Side& S = sides[f];
            if (cell.saddles >> f & 1) {
                // Each corner on the other side from the middle is cut off on its own: its two edges are a piece.
                const bool midInside = cell.middleIn >> f & 1;
                for (int r = 0; r < 4; ++r)
                    if ((cv[S.corner[r]] > 0) != midInside) join(S.edge[(r + 3) % 4], S.edge[r]);
                continue;
            }
            int first = -1;
            for (int r = 0; r < 4; ++r)
                if (crossed[S.edge[r]]) {
                    if (first < 0) first = S.edge[r];
                    else join(first, S.edge[r]);
                }
        }
        cell.piece.fill(-1);
        cell.pieces = 0;
        int rootPiece[12];
        for (int& r : rootPiece) r = -1;
        for (int ed = 0; ed < 12; ++ed) {
            if (!crossed[ed]) continue;
            const int r = root(ed);
            if (rootPiece[r] < 0) rootPiece[r] = std::min(cell.pieces++, 3);
            cell.piece[size_t(ed)] = static_cast<signed char>(rootPiece[r]);
        }
    };
    parallelFor(cells.size(), threads, [&](size_t from, size_t to) {
        for (size_t n = from; n < to; ++n) {
            const Corners c = cornersOf(n);
            Cell& cell = info[n];
            for (int f = 0; f < 6; ++f) {
                const Side& S = sides[f];
                if (!(c.crossed[S.edge[0]] && c.crossed[S.edge[1]] && c.crossed[S.edge[2]] && c.crossed[S.edge[3]])) continue;
                cell.saddles |= static_cast<unsigned char>(1 << f);
                const bool in = c.edgeOfGrid ? (c.v[S.corner[0]] + c.v[S.corner[1]] + c.v[S.corner[2]] + c.v[S.corner[3]]) > 0
                                             : evalF(0.25 * (c.at[S.corner[0]] + c.at[S.corner[1]] + c.at[S.corner[2]] + c.at[S.corner[3]])) < 0;
                if (in) cell.middleIn |= static_cast<unsigned char>(1 << f);
            }
            findPieces(cell, c.v, c.crossed);
        }
    });
    // Card 77L (SDFToMesh not closed: box, ball, blend, twist): where both cubes sharing a saddle face have its two lines
    // in one piece, the two pieces' points would be joined by two sides at one place, with four faces on it. The face is
    // then decided the other way: that cuts the piece in two in both cubes (a closed loop of crossings joined up again the
    // other way round is two loops), so it only ever divides, and the mesh is a closed manifold.
    for (size_t n = 0; n < cells.size(); ++n) {
        if (!info[n].saddles) continue;
        for (int axis = 0; axis < 3; ++axis) {
            const int f = 2 * axis + 1;  // the upper side; the cube beyond has it as its lower one
            if (!(info[n].saddles >> f & 1)) continue;
            const Corners c = cornersOf(n);
            size_t at[3] = {c.i, c.j, c.k};
            ++at[axis];
            if (at[0] >= cx || at[1] >= cy || at[2] >= cz) continue;
            const int other = slotOf[cellOf(at[0], at[1], at[2])];
            if (other < 0) continue;
            const auto onePiece = [&](const Cell& cell, const Side& S) {
                const signed char p = cell.piece[size_t(S.edge[0])];
                return p == cell.piece[size_t(S.edge[1])] && p == cell.piece[size_t(S.edge[2])] && p == cell.piece[size_t(S.edge[3])];
            };
            Cell& far = info[size_t(other)];
            if (!onePiece(info[n], sides[f]) || !onePiece(far, sides[f - 1])) continue;
            info[n].middleIn ^= static_cast<unsigned char>(1 << f);
            if ((info[n].middleIn >> f & 1) != (far.middleIn >> (f - 1) & 1)) far.middleIn ^= static_cast<unsigned char>(1 << (f - 1));
            far.saddles |= static_cast<unsigned char>(1 << (f - 1));
            findPieces(info[n], c.v, c.crossed);
            const Corners o = cornersOf(size_t(other));
            findPieces(far, o.v, o.crossed);
        }
    }
    parallelFor(cells.size(), threads, [&](size_t from, size_t to) {
        for (size_t n = from; n < to; ++n) {
            const Corners cc = cornersOf(n);
            const ON_3dPoint* corner = cc.at;
            const double* cv = cc.v;
            const bool edgeOfGrid = cc.edgeOfGrid;
            Cell& cell = info[n];
            // Each piece's point.
            for (int pc = 0; pc < cell.pieces && pc < 4; ++pc) {
                double ata[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}}, atb[3] = {0, 0, 0};
                ON_3dVector mass(0, 0, 0);
                int count = 0;
                for (int ed = 0; ed < 12; ++ed) {
                    if (cell.piece[size_t(ed)] != pc) continue;
                    const double v0 = cv[kEdges[ed][0]], v1 = cv[kEdges[ed][1]];
                    const ON_3dPoint p0 = corner[kEdges[ed][0]], p1 = corner[kEdges[ed][1]];
                    double t = std::clamp(v0 / (v0 - v1), 0.0, 1.0);
                    ON_3dPoint p = p0 + t * (p1 - p0);
                    ON_3dVector nrm;
                    if (edgeOfGrid) {
                        // At the grid's outer layer (forced outside) the surface closes flat: its plane faces out.
                        nrm = v0 > 0 ? p1 - p0 : p0 - p1;
                    } else {
                        // Along the edge to where the field is 0 (false position on the field itself).
                        double lo = 0, hi = 1, flo = evalF(p0), fhi = evalF(p1);
                        if ((flo < 0) != (fhi < 0)) {
                            for (int it = 0; it < 6; ++it) {
                                const double m = std::clamp(lo + flo / (flo - fhi) * (hi - lo), lo + 1e-3 * (hi - lo), hi - 1e-3 * (hi - lo));
                                const double fm = evalF(p0 + m * (p1 - p0));
                                if ((fm < 0) == (flo < 0)) lo = m, flo = fm;
                                else hi = m, fhi = fm;
                            }
                            t = std::abs(flo) < std::abs(fhi) ? lo : hi;
                            p = p0 + t * (p1 - p0);
                        }
                        nrm = gradF(p, e);
                    }
                    mass += ON_3dVector(p);
                    ++count;
                    if (!nrm.Unitize()) continue;
                    for (int r = 0; r < 3; ++r) {
                        for (int s2 = 0; s2 < 3; ++s2) ata[r][s2] += nrm[r] * nrm[s2];
                        atb[r] += nrm[r] * (nrm * ON_3dVector(p));
                    }
                }
                if (count == 0) {
                    cell.point[size_t(pc)] = 0.5 * (corner[0] + corner[7]);
                    continue;
                }
                mass /= count;
                // Solve ata * x = atb about the mass point, leaving out directions the planes hardly fix.
                double r[3];
                for (int a = 0; a < 3; ++a) r[a] = atb[a] - (ata[a][0] * mass.x + ata[a][1] * mass.y + ata[a][2] * mass.z);
                double m[3][3], w[3], v[3][3];
                for (int a = 0; a < 3; ++a)
                    for (int b = 0; b < 3; ++b) m[a][b] = ata[a][b];
                symmetricEigen(m, w, v);
                const double top = std::max({w[0], w[1], w[2], 1e-12});
                ON_3dVector dx(0, 0, 0);
                int rank = 0;
                for (int a = 0; a < 3; ++a) {
                    if (w[a] < 0.05 * top) continue;
                    ++rank;
                    const double proj = (v[0][a] * r[0] + v[1][a] * r[1] + v[2][a] * r[2]) / w[a];
                    dx += proj * ON_3dVector(v[0][a], v[1][a], v[2][a]);
                }
                ON_3dPoint x(mass + dx);
                // Card 77L: a sharp edge or corner up to a cell outside the cube, kept for sharpenFeatures (which moves the
                // point there when the faces round it allow it).
                if (sharpen && rank >= 2 && !edgeOfGrid) {
                    double out = 0;
                    for (int a = 0; a < 3; ++a) out = std::max({out, corner[0][a] - x[a], x[a] - corner[7][a]});
                    if (out < g.h && std::abs(evalF(x)) < 0.02 * g.h)
                        cell.sharpRank[size_t(pc)] = static_cast<signed char>(rank), cell.sharpAt[size_t(pc)] = x;
                }
                // A point straying out of its own cube would fold the triangles: it stops at the cube's side (an edge
                // or corner of the shape just beyond stays as near as it can; points that meet are joined below). A
                // cube with more than one piece uses each piece's middle.
                if (cell.pieces > 1) x = ON_3dPoint(mass);
                const double inset = 1e-4 * g.h;  // just inside, so two cubes' points never meet
                for (int a = 0; a < 3; ++a) x[a] = std::clamp(x[a], corner[0][a] + inset, corner[7][a] - inset);
                // 修正 2026-11-19 (user: a spike where a box's edge fades into a blend, a notch at a seam): where the
                // planes are nearly but not quite parallel (an edge fading out) the least squares point is pushed off
                // the surface. A point not on the surface (the field there more than a twentieth of a cell) is the
                // crossings' middle moved onto the surface instead (a sharp edge or corner's point is on it, and stays).
                if (!edgeOfGrid && std::abs(evalF(x)) > 0.05 * g.h) {
                    ON_3dPoint y(mass);
                    for (int it = 0; it < 3; ++it) {
                        const double d = evalF(y);
                        const ON_3dVector gr = gradF(y, e);
                        const double gg = gr * gr;
                        if (gg < 1e-12 || std::abs(d) < 1e-6 * g.h) break;
                        y -= (d / gg) * gr;
                    }
                    for (int a = 0; a < 3; ++a) y[a] = std::clamp(y[a], corner[0][a] + inset, corner[7][a] - inset);
                    x = y;
                }
                cell.point[size_t(pc)] = x;
            }
        }
    });
    // The points, numbered.
    std::vector<int> firstVertex(cells.size());
    std::vector<ON_3dPoint> pts;
    pts.reserve(cells.size());
    for (size_t n = 0; n < cells.size(); ++n) {
        firstVertex[n] = int(pts.size());
        for (int pc = 0; pc < std::min(info[n].pieces, 4); ++pc) pts.push_back(info[n].point[size_t(pc)]);
    }
    // Points at one place (a box's corner on a grid node is every neighbouring cube's point) made one, so the quads
    // there lose a corner instead of leaving a gap.
    std::vector<int> same(pts.size());
    {
        std::map<std::array<long long, 3>, int> at;
        const double q = g.h * 1e-7;
        for (size_t n = 0; n < pts.size(); ++n) {
            const std::array<long long, 3> key{std::llround(pts[n].x / q), std::llround(pts[n].y / q), std::llround(pts[n].z / q)};
            same[n] = at.emplace(key, int(n)).first->second;
        }
    }
    // A quad across every grid edge the surface crosses (inside to outside), facing outwards.
    std::vector<std::array<int, 3>> tris;
    tris.reserve(pts.size() * 2);
    auto tri = [&](int a, int b, int d) {
        if (a == b || b == d || a == d) return;  // a corner merged away: the quad is a triangle
        tris.push_back({a, b, d});
    };
    auto area = [&](int a, int b, int d) {
        if (a == b || b == d || a == d) return 1e300;  // dropped, fine
        return ON_CrossProduct(pts[size_t(b)] - pts[size_t(a)], pts[size_t(d)] - pts[size_t(a)]).Length();
    };
    const size_t lim[3] = {nx, ny, nz};
    for (int axis = 0; axis < 3; ++axis) {
        const int u = (axis + 1) % 3, w = (axis + 2) % 3;
        for (size_t k = 0; k < nz; ++k)
            for (size_t j = 0; j < ny; ++j)
                for (size_t i = 0; i < nx; ++i) {
                    const size_t at[3] = {i, j, k};
                    if (at[axis] + 1 >= lim[axis] || at[u] == 0 || at[w] == 0 || at[u] + 1 >= lim[u] || at[w] + 1 >= lim[w]) continue;
                    size_t next[3] = {i, j, k};
                    ++next[axis];
                    const bool in0 = val(at[0], at[1], at[2]) > 0, in1 = val(next[0], next[1], next[2]) > 0;
                    if (in0 == in1) continue;
                    int q[4];
                    static const int du[4] = {-1, 0, 0, -1}, dw[4] = {-1, -1, 0, 0};
                    bool ok = true;
                    for (int r = 0; r < 4 && ok; ++r) {
                        size_t cc[3] = {i, j, k};
                        cc[u] = size_t(long(cc[u]) + du[r]);
                        cc[w] = size_t(long(cc[w]) + dw[r]);
                        const int slot = slotOf[cellOf(cc[0], cc[1], cc[2])];
                        if (slot < 0) {
                            ok = false;
                            break;
                        }
                        // This grid edge as one of that cube's own edges: its u and w bits are 1 where the cube lies below.
                        const int pc = info[size_t(slot)].piece[size_t(edgeAt[axis][du[r] < 0 ? 1 : 0][dw[r] < 0 ? 1 : 0])];
                        if (pc < 0) {
                            ok = false;
                            break;
                        }
                        q[r] = same[size_t(firstVertex[size_t(slot)] + pc)];
                    }
                    if (!ok) continue;
                    if (!in0) std::swap(q[1], q[3]);  // the surface faces the other way here
                    // Two triangles, cut along the shorter diagonal, unless that makes a sliver (three points in a line,
                    // as along a straight sharp edge) and the other does not.
                    const double tiny = 1e-9 * g.h * g.h;
                    const bool aThin = std::min(area(q[0], q[1], q[2]), area(q[0], q[2], q[3])) <= tiny;
                    const bool bThin = std::min(area(q[0], q[1], q[3]), area(q[1], q[2], q[3])) <= tiny;
                    bool cutA = pts[size_t(q[0])].DistanceTo(pts[size_t(q[2])]) <= pts[size_t(q[1])].DistanceTo(pts[size_t(q[3])]);
                    if (aThin != bThin) cutA = !aThin;
                    if (cutA) {
                        tri(q[0], q[1], q[2]);
                        tri(q[0], q[2], q[3]);
                    } else {
                        tri(q[0], q[1], q[3]);
                        tri(q[1], q[2], q[3]);
                    }
                }
    }
    if (tris.empty()) return {};
    if (sharpen) {
        std::vector<SharpTarget> targets;
        for (size_t n = 0; n < cells.size(); ++n)
            for (int pc = 0; pc < std::min(info[n].pieces, 4); ++pc)
                if (info[n].sharpRank[size_t(pc)] > 0)
                    targets.push_back({same[size_t(firstVertex[n] + pc)], info[n].sharpAt[size_t(pc)], info[n].sharpRank[size_t(pc)]});
        sharpenFeatures(pts, tris, std::move(targets), evalF, g.h);
    }
    ON_Mesh mesh(int(tris.size()), int(pts.size()), false, false);
    for (size_t n = 0; n < pts.size(); ++n) mesh.SetVertex(int(n), pts[n]);
    for (size_t n = 0; n < tris.size(); ++n) mesh.SetTriangle(int(n), tris[n][0], tris[n][1], tris[n][2]);
    mesh.CullUnusedVertices();
    mesh.ComputeVertexNormals();
    return mesh;
}

// ---------------------------------------------------------------- the file

constexpr int kFileVersion = 3;  // 2: blend style and steps (修正 2026-11-19); 3: a part's source object (card 54A)
thread_local int tReadVersion = kFileVersion;

bool writeNode(ON_BinaryArchive& a, const SdfNode& n)
{
    bool ok = a.WriteString(ON_String(n.name.c_str())) && a.WriteInt(int(n.shape)) && a.WriteInt(int(n.op)) &&
              a.WriteDouble(n.blend) && a.WriteDouble(n.depth) && a.WriteVector(n.size) && a.WriteDouble(n.rounding);
    ok = ok && a.WriteInt(int(n.loops.size()));
    for (const auto& l : n.loops) {
        ok = ok && a.WriteInt(int(l.size()));
        for (const ON_2dPoint& p : l) ok = ok && a.WriteDouble(p.x) && a.WriteDouble(p.y);
    }
    const bool hasField = n.field && n.field->count() > 0;
    ok = ok && a.WriteBool(hasField);
    if (hasField) {
        const ScalarGrid& g = *n.field;
        ok = ok && a.WritePoint(g.origin) && a.WriteDouble(g.h) && a.WriteInt(int(g.nx)) && a.WriteInt(int(g.ny)) &&
             a.WriteInt(int(g.nz));
        ok = ok && a.WriteCompressedBuffer(g.v.size() * sizeof(float), g.v.data());
    }
    ok = ok && a.WriteXform(n.xform);
    ok = ok && a.WriteInt(int(n.mods.size()));
    for (const SdfModifier& m : n.mods)
        ok = ok && a.WriteInt(int(m.kind)) && a.WriteDouble(m.a) && a.WriteDouble(m.b) && a.WriteInt(m.count) && a.WriteInt(m.axis);
    ok = ok && a.WriteBool(n.hidden) && a.WriteColor(n.colour);
    ok = ok && a.WriteInt(int(n.blendStyle)) && a.WriteInt(n.steps);
    // 3: the source object (card 54A)
    ok = ok && a.WriteBool(bool(n.source));
    if (n.source) ok = ok && a.WriteObject(n.source.get()) && a.WriteUuid(n.sourceId);
    ok = ok && a.WriteInt(int(n.children.size()));
    for (const SdfNode& k : n.children) ok = ok && writeNode(a, k);
    return ok;
}

bool readNode(ON_BinaryArchive& a, SdfNode& n, int depth)
{
    if (depth > 64) return false;
    ON_String name;
    int shape = 0, op = 0, nl = 0;
    bool ok = a.ReadString(name) && a.ReadInt(&shape) && a.ReadInt(&op) && a.ReadDouble(&n.blend) && a.ReadDouble(&n.depth) &&
              a.ReadVector(n.size) && a.ReadDouble(&n.rounding);
    if (!ok || shape < 0 || shape > int(SdfShape::Field) || op < 0 || op > int(SdfOp::Deboss)) return false;
    n.name = name.Array() ? name.Array() : "";
    n.shape = SdfShape(shape);
    n.op = SdfOp(op);
    ok = a.ReadInt(&nl) && nl >= 0 && nl < 100000;
    for (int i = 0; ok && i < nl; ++i) {
        int np = 0;
        ok = a.ReadInt(&np) && np >= 0 && np < 10000000;
        std::vector<ON_2dPoint> l(ok ? size_t(np) : 0);
        for (int j = 0; ok && j < np; ++j) ok = a.ReadDouble(&l[size_t(j)].x) && a.ReadDouble(&l[size_t(j)].y);
        n.loops.push_back(std::move(l));
    }
    bool hasField = false;
    ok = ok && a.ReadBool(&hasField);
    if (ok && hasField) {
        auto g = std::make_shared<ScalarGrid>();
        int nx = 0, ny = 0, nz = 0;
        ok = a.ReadPoint(g->origin) && a.ReadDouble(&g->h) && a.ReadInt(&nx) && a.ReadInt(&ny) && a.ReadInt(&nz) && nx > 0 &&
             ny > 0 && nz > 0 && double(nx) * ny * nz < 4e8;
        size_t size = 0;
        bool failed = false;
        if (ok) {
            g->nx = size_t(nx), g->ny = size_t(ny), g->nz = size_t(nz);
            ok = a.ReadCompressedBufferSize(&size) && size == g->count() * sizeof(float);
        }
        if (ok) {
            g->v.resize(g->count());
            ok = a.ReadCompressedBuffer(size, g->v.data(), &failed) && !failed;
        }
        if (ok) n.field = std::move(g);
    }
    int nm = 0;
    ok = ok && a.ReadXform(n.xform) && a.ReadInt(&nm) && nm >= 0 && nm < 10000;
    for (int i = 0; ok && i < nm; ++i) {
        SdfModifier m;
        int kind = 0;
        ok = a.ReadInt(&kind) && a.ReadDouble(&m.a) && a.ReadDouble(&m.b) && a.ReadInt(&m.count) && a.ReadInt(&m.axis) && kind >= 0 &&
             kind <= int(SdfModKind::Noise);
        m.kind = SdfModKind(kind);
        n.mods.push_back(m);
    }
    int nc = 0;
    ok = ok && a.ReadBool(&n.hidden) && a.ReadColor(n.colour);
    if (ok && tReadVersion >= 2) {
        int style = 0;
        ok = a.ReadInt(&style) && a.ReadInt(&n.steps) && style >= 0 && style <= int(SdfBlendStyle::Stairs);
        n.blendStyle = SdfBlendStyle(style);
        n.steps = std::clamp(n.steps, 1, 64);
    }
    if (ok && tReadVersion >= 3) {
        bool hasSource = false;
        ok = a.ReadBool(&hasSource);
        if (ok && hasSource) {
            ON_Object* obj = nullptr;
            ok = a.ReadObject(&obj) == 1 && a.ReadUuid(n.sourceId);
            if (auto* g = ON_Geometry::Cast(obj); ok && g) n.source = std::shared_ptr<const ON_Geometry>(g);
            else delete obj;
        }
    }
    ok = ok && a.ReadInt(&nc) && nc >= 0 && nc < 100000;
    for (int i = 0; ok && i < nc; ++i) {
        SdfNode k;
        ok = readNode(a, k, depth + 1);
        n.children.push_back(std::move(k));
    }
    return ok;
}

bool writeTree(ON_BinaryArchive& a, const SdfTree& t)
{
    return a.WriteInt(kFileVersion) && a.WriteInt(t.resolution) && a.WriteInt(t.coarse) && writeNode(a, t.root);
}

bool readTree(ON_BinaryArchive& a, SdfTree& t)
{
    int version = 0;
    if (!a.ReadInt(&version) || version < 1 || version > kFileVersion) return false;
    tReadVersion = version;
    if (!a.ReadInt(&t.resolution) || !a.ReadInt(&t.coarse)) return false;
    t.resolution = std::clamp(t.resolution, 4, 1024);
    t.coarse = std::clamp(t.coarse, 4, 1024);
    // 修正 2026-11-19: objects made with the first defaults (64 idle, 32 while dragging) take the finer new ones.
    if (t.resolution == 64 && t.coarse == 32) t.resolution = SdfTree().resolution, t.coarse = SdfTree().coarse;
    t.root = SdfNode();
    return readNode(a, t.root, 0) && t.root.isGroup();
}

// ---------------------------------------------------------------- the user data

// The tree an SDF object's mesh carries. Its place in the model is the user data's own transform (m_userdata_xform),
// which openNURBS turns with the mesh; the tree itself is shared between copies (never changed once made).
class DnSdfData : public ON_UserData {
    ON_OBJECT_DECLARE(DnSdfData);

public:
    DnSdfData()
    {
        m_userdata_uuid = ON_CLASS_ID(DnSdfData);
        m_application_uuid = ON_UuidFromString("6b0a3f6e-6a5d-4d43-9c2e-2f3f5e0d6b71");  // DNURBS
        m_userdata_copycount = 1;
    }
    std::shared_ptr<const SdfTree> tree;
    int vertexCount = 0, faceCount = 0;  // the mesh the tree was saved with

    bool GetDescription(ON_wString& description) override
    {
        description = L"Sophicfire SDF tree";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        const SdfTree empty;
        bool ok = a.WriteInt(vertexCount) && a.WriteInt(faceCount) && writeTree(a, tree ? *tree : empty);
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        auto t = std::make_shared<SdfTree>();
        bool ok = major == 1 && a.ReadInt(&vertexCount) && a.ReadInt(&faceCount) && readTree(a, *t);
        if (ok) tree = std::move(t);
        return a.EndRead3dmChunk() && ok;
    }
};

ON_OBJECT_IMPLEMENT(DnSdfData, ON_UserData, "c3f1a8d2-7e46-4b19-a5d0-8e2b6f4c9a37");

const DnSdfData* sdfData(const ON_Geometry& geometry)
{
    const auto* m = ON_Mesh::Cast(&geometry);
    if (!m) return nullptr;
    const auto* d = DnSdfData::Cast(m->GetUserData(ON_CLASS_ID(DnSdfData)));
    if (!d || !d->tree) return nullptr;
    if (d->vertexCount != m->VertexCount() || d->faceCount != m->FaceCount()) return nullptr;  // edited as a mesh since
    return d;
}

ON_Mesh attachTree(ON_Mesh m, const SdfTree& t, const ON_Xform& toWorld)
{
    auto* d = new DnSdfData;
    d->tree = std::make_shared<const SdfTree>(t);
    d->m_userdata_xform = toWorld;
    d->vertexCount = m.VertexCount();
    d->faceCount = m.FaceCount();
    if (!m.AttachUserData(d)) delete d;
    return m;
}

// ---------------------------------------------------------------- noise

double fade(double t) { return t * t * t * (t * (t * 6 - 15) + 10); }

std::uint32_t hash3(int x, int y, int z)
{
    std::uint32_t h = std::uint32_t(x) * 0x8da6b343u ^ std::uint32_t(y) * 0xd8163841u ^ std::uint32_t(z) * 0xcb1ab31fu;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}

double corner(int x, int y, int z, double fx, double fy, double fz)
{
    // One of twelve edge directions of a cube, picked by the hash.
    static const double g[12][3] = {{1, 1, 0}, {-1, 1, 0}, {1, -1, 0}, {-1, -1, 0}, {1, 0, 1}, {-1, 0, 1},
                                    {1, 0, -1}, {-1, 0, -1}, {0, 1, 1}, {0, -1, 1}, {0, 1, -1}, {0, -1, -1}};
    const double* v = g[hash3(x, y, z) % 12];
    return v[0] * fx + v[1] * fy + v[2] * fz;
}

}  // namespace

// ---------------------------------------------------------------- names

const char* sdfShapeName(SdfShape s)
{
    switch (s) {
    case SdfShape::Group: return "Group";
    case SdfShape::Sphere: return "Sphere";
    case SdfShape::Box: return "Box";
    case SdfShape::Cylinder: return "Cylinder";
    case SdfShape::Capsule: return "Capsule";
    case SdfShape::Cone: return "Cone";
    case SdfShape::Torus: return "Torus";
    case SdfShape::Plane: return "Plane";
    case SdfShape::Extrude: return "Extrude";
    case SdfShape::Revolve: return "Revolve";
    case SdfShape::Field: return "Field";
    }
    return "Sphere";
}

const char* sdfOpName(SdfOp o)
{
    switch (o) {
    case SdfOp::Union: return "Union";
    case SdfOp::Subtract: return "Subtract";
    case SdfOp::Intersect: return "Intersect";
    case SdfOp::Push: return "Push";
    case SdfOp::Emboss: return "Emboss";
    case SdfOp::Deboss: return "Deboss";
    }
    return "Union";
}

const char* sdfModName(SdfModKind m)
{
    switch (m) {
    case SdfModKind::Round: return "Round";
    case SdfModKind::Shell: return "Shell";
    case SdfModKind::Twist: return "Twist";
    case SdfModKind::Bend: return "Bend";
    case SdfModKind::Taper: return "Taper";
    case SdfModKind::Repeat: return "Repeat";
    case SdfModKind::RadialRepeat: return "RadialRepeat";
    case SdfModKind::Mirror: return "Mirror";
    case SdfModKind::Noise: return "Noise";
    }
    return "Round";
}

std::optional<SdfShape> sdfShapeNamed(const std::string& name)
{
    const std::string t = lower(name);
    for (int i = 0; i <= int(SdfShape::Field); ++i)
        if (t == lower(sdfShapeName(SdfShape(i)))) return SdfShape(i);
    return std::nullopt;
}

std::optional<SdfOp> sdfOpNamed(const std::string& name)
{
    const std::string t = lower(name);
    for (int i = 0; i <= int(SdfOp::Deboss); ++i)
        if (t == lower(sdfOpName(SdfOp(i)))) return SdfOp(i);
    if (t == "difference") return SdfOp::Subtract;
    return std::nullopt;
}

std::optional<SdfModKind> sdfModNamed(const std::string& name)
{
    const std::string t = lower(name);
    for (int i = 0; i <= int(SdfModKind::Noise); ++i)
        if (t == lower(sdfModName(SdfModKind(i)))) return SdfModKind(i);
    if (t == "onion") return SdfModKind::Shell;
    if (t == "symmetry") return SdfModKind::Mirror;
    if (t == "displace") return SdfModKind::Noise;
    return std::nullopt;
}

bool sdfModIsDomain(SdfModKind m)
{
    return m == SdfModKind::Twist || m == SdfModKind::Bend || m == SdfModKind::Taper || m == SdfModKind::Repeat ||
           m == SdfModKind::RadialRepeat || m == SdfModKind::Mirror;
}

// ---------------------------------------------------------------- paths

std::string sdfPathText(const SdfPath& p)
{
    std::string s;
    for (size_t i = 0; i < p.size(); ++i) s += (i ? "/" : "") + std::to_string(p[i]);
    return s;
}

std::optional<SdfPath> sdfPathRead(const std::string& text)
{
    SdfPath p;
    std::string cur;
    for (char c : text + "/") {
        if (c == '/') {
            if (cur.empty()) continue;
            try {
                p.push_back(std::stoi(cur));
            } catch (...) {
                return std::nullopt;
            }
            cur.clear();
        } else if (std::isdigit(static_cast<unsigned char>(c))) {
            cur += c;
        } else if (c != ' ') {
            return std::nullopt;
        }
    }
    return p;
}

SdfNode* sdfAt(SdfTree& t, const SdfPath& p)
{
    SdfNode* n = &t.root;
    for (int i : p) {
        if (i < 0 || size_t(i) >= n->children.size()) return nullptr;
        n = &n->children[size_t(i)];
    }
    return n;
}

const SdfNode* sdfAt(const SdfTree& t, const SdfPath& p) { return sdfAt(const_cast<SdfTree&>(t), p); }

std::vector<std::pair<SdfPath, int>> sdfPaths(const SdfTree& t)
{
    std::vector<std::pair<SdfPath, int>> out;
    std::function<void(const SdfNode&, SdfPath)> walk = [&](const SdfNode& n, SdfPath p) {
        out.emplace_back(p, int(p.size()));
        for (size_t i = 0; i < n.children.size(); ++i) {
            SdfPath q = p;
            q.push_back(int(i));
            walk(n.children[i], q);
        }
    };
    walk(t.root, {});
    return out;
}

ON_Xform sdfToTree(const SdfTree& t, const SdfPath& p)
{
    ON_Xform x = t.root.xform;
    const SdfNode* n = &t.root;
    for (int i : p) {
        if (i < 0 || size_t(i) >= n->children.size()) break;
        n = &n->children[size_t(i)];
        x = x * n->xform;
    }
    return x;
}

SdfNode sdfDefaultPart(SdfShape s, double scale, const SdfTree* t)
{
    SdfNode n;
    n.shape = s;
    const double k = scale > 0 ? scale : 1;
    switch (s) {
    case SdfShape::Sphere: n.size = ON_3dVector(k, k, k); break;
    case SdfShape::Box: n.size = ON_3dVector(2 * k, 2 * k, 2 * k); break;
    case SdfShape::Cylinder: n.size = ON_3dVector(k, k, 2 * k); break;
    case SdfShape::Capsule: n.size = ON_3dVector(0.5 * k, 0.5 * k, 3 * k); break;
    case SdfShape::Cone: n.size = ON_3dVector(k, 0, 2 * k); break;
    case SdfShape::Torus: n.size = ON_3dVector(k, 0.3 * k, 0); break;
    case SdfShape::Extrude: n.size = ON_3dVector(1, 1, k); break;
    default: break;
    }
    int same = 0;
    if (t)
        for (const auto& [path, depth] : sdfPaths(*t))
            if (const SdfNode* o = sdfAt(*t, path); o && o->shape == s && !path.empty()) ++same;
    n.name = std::string(sdfShapeName(s)) + " " + std::to_string(same + 1);
    return n;
}

// ---------------------------------------------------------------- distances

double sdfSmin(double a, double b, double k)
{
    if (k <= 0) return std::min(a, b);
    const double h = std::max(k - std::abs(a - b), 0.0) / k;
    return std::min(a, b) - h * h * k * 0.25;
}

double sdfSmax(double a, double b, double k) { return -sdfSmin(-a, -b, k); }

double sdfChamferMin(double a, double b, double k)
{
    if (k <= 0) return std::min(a, b);
    // The plane cutting the corner at 45°, k back from where the two surfaces meet.
    return std::min(std::min(a, b), (a + b - k) * std::sqrt(0.5));
}

double sdfChamferMax(double a, double b, double k) { return -sdfChamferMin(-a, -b, k); }

double sdfStairsMin(double a, double b, double k, int steps)
{
    if (k <= 0 || steps < 1) return std::min(a, b);
    // Across the band k wide the seam follows a saw that climbs in `steps` equal stairs.
    const double s = k / steps, u = b - k, w = u - a + s;
    const double saw = w - 2 * s * std::floor(w / (2 * s));  // w modulo 2s, always 0..2s
    return std::min(std::min(a, b), 0.5 * (u + a + std::abs(saw - s)));
}

double sdfStairsMax(double a, double b, double k, int steps) { return -sdfStairsMin(-a, -b, k, steps); }

const char* sdfBlendStyleName(SdfBlendStyle s)
{
    switch (s) {
    case SdfBlendStyle::Round: return "Round";
    case SdfBlendStyle::Chamfer: return "Chamfer";
    case SdfBlendStyle::Stairs: return "Stairs";
    }
    return "Round";
}

std::optional<SdfBlendStyle> sdfBlendStyleNamed(const std::string& name)
{
    for (SdfBlendStyle s : {SdfBlendStyle::Round, SdfBlendStyle::Chamfer, SdfBlendStyle::Stairs})
        if (lower(name) == lower(sdfBlendStyleName(s))) return s;
    return std::nullopt;
}

double sdfLoops2D(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& p) { return loopsDistance(loops, p, false); }

double sdfNoise(const ON_3dPoint& p)
{
    const int x0 = int(std::floor(p.x)), y0 = int(std::floor(p.y)), z0 = int(std::floor(p.z));
    const double fx = p.x - x0, fy = p.y - y0, fz = p.z - z0;
    const double u = fade(fx), v = fade(fy), w = fade(fz);
    auto lerp = [](double a, double b, double t) { return a + (b - a) * t; };
    const double x00 = lerp(corner(x0, y0, z0, fx, fy, fz), corner(x0 + 1, y0, z0, fx - 1, fy, fz), u);
    const double x10 = lerp(corner(x0, y0 + 1, z0, fx, fy - 1, fz), corner(x0 + 1, y0 + 1, z0, fx - 1, fy - 1, fz), u);
    const double x01 = lerp(corner(x0, y0, z0 + 1, fx, fy, fz - 1), corner(x0 + 1, y0, z0 + 1, fx - 1, fy, fz - 1), u);
    const double x11 = lerp(corner(x0, y0 + 1, z0 + 1, fx, fy - 1, fz - 1), corner(x0 + 1, y0 + 1, z0 + 1, fx - 1, fy - 1, fz - 1), u);
    return lerp(lerp(x00, x10, v), lerp(x01, x11, v), w);
}

double sdfDistance(const SdfNode& n, const ON_3dPoint& p)
{
    if (n.hidden) return kFar;
    return evalC(compile(n), p);
}

double sdfDistance(const SdfTree& t, const ON_3dPoint& p) { return sdfDistance(t.root, p); }

std::vector<double> sdfDistances(const SdfTree& t, const std::vector<ON_3dPoint>& points, double* partsPerBlock)
{
    std::vector<double> out(points.size(), 0.0);
    if (partsPerBlock) *partsPerBlock = 0;
    if (points.empty()) return out;
    const Compiled c = compile(t.root);
    ON_BoundingBox box;
    for (const ON_3dPoint& p : points) box.Set(p, true);
    const ON_3dVector ext = box.m_max - box.m_min;
    const NearParts np = nearParts(c, box, std::max({ext.x, ext.y, ext.z, 1e-9}) / 32, 0);
    if (partsPerBlock) *partsPerBlock = np.partsPerList();
    parallelFor(points.size(), 0, [&](size_t a, size_t b) {
        for (size_t i = a; i < b; ++i) out[i] = np.at(points[i]);
    });
    return out;
}

ON_BoundingBox sdfBounds(const SdfTree& t)
{
    const Bounds b = boundsOf(t.root);
    return b.box;
}

// ---------------------------------------------------------------- meshing

// Roadmap 15, item 2: DNURBS_SDF_TIMES=1 prints what each stage of the meshing took (stderr), for measuring.
bool sdfTimes()
{
    static const bool on = std::getenv("DNURBS_SDF_TIMES") != nullptr;
    return on;
}
struct StageClock {
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    double lap()
    {
        const auto t1 = std::chrono::steady_clock::now();
        const double s = std::chrono::duration<double>(t1 - t0).count();
        t0 = t1;
        return s;
    }
};

void sdfSetNearParts(bool on) { nearPartsOn() = on; }

ON_Mesh sdfMesh(const SdfTree& t, const SdfMeshSettings& s, const std::function<bool(double)>& progress)
{
    StageClock clock;
    const ON_BoundingBox box = sdfBounds(t);
    if (!box.IsValid() || sdfPartCount(t) == 0) return {};
    const double longest = std::max({box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y, box.m_max.z - box.m_min.z, 1e-6});
    const double h = longest / std::clamp(s.resolution, 4, 1024);
    ScalarGrid g = ScalarGrid::over(box, h, 2 * h);
    if (g.count() == 0 || g.count() > 200'000'000) return {};
    const Compiled c = compile(t.root);
    // Roadmap 15, item 2: each block of 4 x 4 x 4 cells works out only the parts that reach it (the same values).
    // A block further from the surface than two cells holds no cell the surface crosses: its nodes take the value at
    // its middle (the sign is what the meshing reads there). The other blocks are cut down to single cells.
    // Moving points onto sharp edges asks some hundreds of values in each cell it works in (crowded cells are cut
    // again), plain meshing some dozens (they are not: cutting would cost more than it saves).
    const NearParts np = nearParts(c, ON_BoundingBox(g.origin, g.node(g.nx - 1, g.ny - 1, g.nz - 1)), 4 * h, s.threads, 2 * h, s.dual && s.sharpen ? 16 : 0);
    const double partsS = clock.lap();
    // Inside positive (isoSurface faces from above the level to below: outwards).
    std::atomic<bool> stop{false};
    const size_t slices = g.nz;
    std::atomic<size_t> slicesDone{0};
    parallelFor(slices, s.threads, [&](size_t k0, size_t k1) {
        for (size_t k = k0; k < k1 && !stop; ++k) {
            for (size_t j = 0; j < g.ny; ++j)
                for (size_t i = 0; i < g.nx; ++i) {
                    const ON_3dPoint p = g.node(i, j, k);
                    const NearParts::Block* far = np.on() ? np.blockAt(p) : nullptr;
                    float v = far && far->far ? -far->middle : -float(np.at(p));
                    // The grid's outer layer is always outside, so the surface closes where the grid ends (a plane).
                    if (i == 0 || j == 0 || k == 0 || i + 1 == g.nx || j + 1 == g.ny || k + 1 == g.nz) v = std::min(v, -float(h) * 0.5f);
                    g.v[g.at(i, j, k)] = v;
                }
            ++slicesDone;
        }
    });
    if (progress && !progress(0.6)) return {};
    const double gridS = clock.lap();
    if (s.dual) {
        ON_Mesh d = dualContourWith(g, [&np](const ON_3dPoint& p) { return np.at(p); }, s.threads, s.sharpen);
        if (sdfTimes())
            std::fprintf(stderr, "sdfMesh: %zu x %zu x %zu nodes, %d parts (%.1f a block of %zu): parts %.3f s, grid %.3f s, surface %.3f s (%d faces)\n", g.nx, g.ny, g.nz,
                         sdfPartCount(t), np.partsPerList(), np.lists, partsS, gridS, clock.lap(), d.FaceCount());
        if (d.FaceCount() > 0 && d.IsValid()) {
            d.BoundingBox();
            if (progress) progress(1.0);
            return d;
        }
    }
    ON_Mesh m = isoSurface(g, 0.0);
    if (m.VertexCount() == 0 || m.FaceCount() == 0) return {};
    const int nv = m.VertexCount();
    std::vector<ON_3dPoint> pts(static_cast<size_t>(nv));
    std::vector<ON_3fVector> normals(static_cast<size_t>(nv));
    for (int i = 0; i < nv; ++i) pts[size_t(i)] = m.Vertex(i);
    const double e = h * 0.05;
    parallelFor(size_t(nv), s.threads, [&](size_t a, size_t b) {
        for (size_t i = a; i < b; ++i) {
            ON_3dPoint p = pts[i];
            const ON_3dPoint start = p;
            if (s.project) {
                for (int it = 0; it < 3; ++it) {
                    const double d = evalC(c, p);
                    const ON_3dVector gr = gradientAt(c, p, e);
                    const double gg = gr * gr;
                    if (gg < 1e-12 || std::abs(d) < 1e-9 * longest) break;
                    ON_3dVector step = (d / gg) * gr;
                    if (step.Length() > h) step *= h / step.Length();
                    p -= step;
                }
                if (p.DistanceTo(start) > 1.5 * h) p = start;  // ran off: keep the grid's point
                // Near a sharp edge the point would snap onto one face or the other and fold the triangles there: where
                // the surface turns much between the grid's point and the moved one, the grid's point stays.
                ON_3dVector g0 = gradientAt(c, start, e), g1 = gradientAt(c, p, e);
                if (g0.Unitize() && g1.Unitize() && g0 * g1 < 0.9) p = start;
            }
            pts[i] = p;
            ON_3dVector n = gradientAt(c, p, e);
            if (!n.Unitize()) n = ON_3dVector::ZAxis;
            normals[i] = ON_3fVector(float(n.x), float(n.y), float(n.z));
        }
    });
    for (int i = 0; i < nv; ++i) m.SetVertex(i, pts[size_t(i)]);
    m.m_N.SetCount(0);
    m.m_N.Reserve(nv);
    for (int i = 0; i < nv; ++i) m.m_N.Append(normals[size_t(i)]);
    // 修正 2026-11-19 (user: several SDFNew shapes failed): moved onto the surface, two corners of a small triangle can
    // land on the same point (a cone's tip, a box's edge), and a mesh with such a face is not valid, so the document
    // would not take it. Those faces go (they have no area); should the mesh still not be valid, the grid's points stay.
    if (!m.IsValid()) {
        m.CullDegenerateFaces();
        m.CullUnusedVertices();
        if (!m.IsValid() || m.FaceCount() == 0) {
            m = isoSurface(g, 0.0);
            m.ComputeVertexNormals();
        }
    }
    m.BoundingBox();
    if (progress) progress(1.0);
    return m;
}

// 修正 2026-11-19 (user: stripes and facets on the shading; it should look clean and smooth): every point's normal is
// the field's own (its gradient: the true surface's), whatever shape the triangles round it have. It is taken a little
// way towards the middle of the faces round the point: on a smooth surface that is the point itself, and at a sharp
// edge (split into a copy for each side) it is on that copy's own side, so each side keeps its own normal.
void fieldNormals(ON_Mesh& m, const SdfTree& t)
{
    const int nv = m.VertexCount();
    if (nv == 0) return;
    m.ComputeVertexNormals();
    if (m.m_N.Count() != nv) return;
    std::vector<ON_3dVector> towards(size_t(nv), ON_3dVector::ZeroVector);
    std::vector<int> faces(size_t(nv), 0);
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int n = F.IsQuad() ? 4 : 3;
        ON_3dVector c(0, 0, 0);
        for (int k = 0; k < n; ++k) c += ON_3dVector(m.Vertex(F.vi[k]));
        c /= n;
        for (int k = 0; k < n; ++k) towards[size_t(F.vi[k])] += c - ON_3dVector(m.Vertex(F.vi[k])), ++faces[size_t(F.vi[k])];
    }
    const Compiled c = compile(t.root);
    const ON_BoundingBox box = m.BoundingBox();
    const double e = std::max(box.Diagonal().Length() * 2e-5, 1e-9);
    const double agree = std::cos(70.0 * ON_PI / 180.0);
    // Roadmap 15, item 2: only the parts near each point (the same values).
    const ON_3dVector ext = box.m_max - box.m_min;
    const double blockSize = std::max({ext.x, ext.y, ext.z, 1e-9}) / 32;
    const NearParts np = nearParts(c, box, blockSize, 0, blockSize / 4);  // the points are on the surface or close by
    parallelFor(size_t(nv), 0, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i) {
            ON_3dPoint p = m.Vertex(int(i));
            if (faces[i]) p += 0.25 * towards[i] / faces[i];
            ON_3dVector g = np.gradient(p, e);
            if (!g.Unitize()) continue;
            const ON_3dVector f(m.m_N[int(i)]);
            if (f * g >= agree) m.m_N[int(i)] = ON_3fVector(float(g.x), float(g.y), float(g.z));
        }
    });
}

ON_Mesh sdfObjectMesh(const SdfTree& t, const ON_Xform& toWorld, bool coarse)
{
    SdfMeshSettings s;
    s.resolution = coarse ? t.coarse : t.resolution;
    // 修正 2026-12-22 (user: dragging a part of a 76-part object is very slow): while dragging, points are not moved onto
    // the sharp edges. That step runs on one thread and took more than half of each frame, on an object with no sharp
    // edge at all; the finished mesh (once let go) is sharpened as before.
    s.sharpen = !coarse;
    StageClock clock;
    ON_Mesh m = sdfMesh(t, s);
    if (m.FaceCount() == 0) return {};
    const double meshS = clock.lap();
    double reduceS = 0;
    // 修正 2026-11-19 (user: heavy, then stripes and facets): meshed by dual contouring (sdfMesh) at 128 cells along the
    // longest side the finished (idle) mesh is fine enough for small roundings; it is reduced as far as the shape stays
    // put (the flat parts losing most, sharp edges kept and split so they shade sharp), and its normals come from the field, so the
    // long triangles the reduction leaves on curved parts shade smoothly. While dragging: 64 cells, not reduced.
    if (!coarse && m.FaceCount() > 6000) {
        // As far as the shape stays within a fiftieth of a cell (flat sides thin out most, curved ones keep what they
        // need; a fold where a sharp edge fades into a blend is not flattened into a spike), but no further than a
        // twentieth of the faces.
        const ON_BoundingBox bb = m.BoundingBox();
        const double longest = std::max({bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y, bb.m_max.z - bb.m_min.z});
        ReduceSettings rs;
        rs.target = std::max(2000, m.FaceCount() / 20);
        rs.maxError = 0.02 * longest / std::max(s.resolution, 4);
        rs.creaseAngle = 40;
        ON_Mesh r = reduceMesh(m, rs);
        if (r.FaceCount() > 0 && r.IsValid()) m = std::move(r);
        reduceS = clock.lap();
    }
    fieldNormals(m, t);
    const double normalsS = clock.lap();
    if (!toWorld.IsIdentity()) m.Transform(toWorld);
    ON_Mesh out = attachTree(std::move(m), t, toWorld);
    if (sdfTimes()) std::fprintf(stderr, "sdfObjectMesh: mesh %.3f s, reduce %.3f s, normals %.3f s, attach %.3f s (%d faces)\n", meshS, reduceS, normalsS, clock.lap(), out.FaceCount());
    return out;
}

ON_Mesh sdfCarrier(const SdfTree& t, const ON_Xform& toWorld) { return attachTree(ON_Mesh(), t, toWorld); }

std::optional<SdfObject> sdfOf(const ON_Geometry& geometry)
{
    const DnSdfData* d = sdfData(geometry);
    if (!d) return std::nullopt;
    SdfObject o;
    o.tree = *d->tree;
    o.toWorld = d->m_userdata_xform;
    return o;
}

bool isSdf(const ON_Geometry& geometry) { return sdfData(geometry) != nullptr; }

std::string sdfWrite(const SdfTree& t)
{
    ON_Write3dmBufferArchive a(0, 0, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    if (!writeTree(a, t)) return {};
    return std::string(static_cast<const char*>(a.Buffer()), a.SizeOfArchive());
}

std::optional<SdfTree> sdfRead(const std::string& bytes)
{
    if (bytes.empty()) return std::nullopt;
    ON_Read3dmBufferArchive a(bytes.size(), bytes.data(), false, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    SdfTree t;
    if (!readTree(a, t)) return std::nullopt;
    return t;
}

// ---------------------------------------------------------------- picking

std::optional<SdfHit> sdfRayHit(const SdfTree& t, const ON_Line& ray)
{
    ON_BoundingBox box = sdfBounds(t);
    if (!box.IsValid()) return std::nullopt;
    grow(box, box.Diagonal().Length() * 0.01);
    ON_3dVector dir = ray.Direction();
    if (!dir.Unitize()) return std::nullopt;
    // The part of the line inside the box (slabs).
    double t0 = -kFar, t1 = kFar;
    for (int a = 0; a < 3; ++a) {
        if (std::abs(dir[a]) < 1e-15) {
            if (ray.from[a] < box.m_min[a] || ray.from[a] > box.m_max[a]) return std::nullopt;
            continue;
        }
        double ta = (box.m_min[a] - ray.from[a]) / dir[a], tb = (box.m_max[a] - ray.from[a]) / dir[a];
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta), t1 = std::min(t1, tb);
    }
    if (t0 > t1) return std::nullopt;
    const Compiled c = compile(t.root);
    const double diag = box.Diagonal().Length();
    const double minStep = diag * 1e-4, maxStep = diag / 150;
    double tt = t0, prev = evalC(c, ray.from + tt * dir);
    if (prev <= 0) {
        // Starting inside (a view line from behind): walk until outside first.
        while (tt < t1 && prev <= 0) tt += maxStep, prev = evalC(c, ray.from + tt * dir);
    }
    std::optional<double> hitT;
    for (int i = 0; i < 4000 && tt < t1; ++i) {
        const double step = std::clamp(std::abs(prev) * 0.8, minStep, maxStep);
        const double tn = tt + step;
        const double dn = evalC(c, ray.from + tn * dir);
        if (dn <= 0) {
            double a = tt, b = tn;
            for (int k = 0; k < 40; ++k) {
                const double m = (a + b) / 2;
                (evalC(c, ray.from + m * dir) > 0 ? a : b) = m;
            }
            hitT = (a + b) / 2;
            break;
        }
        tt = tn, prev = dn;
    }
    if (!hitT) return std::nullopt;
    return sdfHitsAt(t, {ray.from + *hitT * dir}).front();
}

namespace {

// Card SDF-PP: the visible primitives with their transforms and compiled distances, worked out once for many points.
struct PartProbe {
    SdfPath path;
    const SdfNode* node = nullptr;
    ON_Xform toParent, toOwn;  // the tree's space -> the parent's / the part's own
    Compiled c;
};

std::vector<PartProbe> partProbes(const SdfTree& t)
{
    std::vector<PartProbe> out;
    for (const auto& [path, depth] : sdfPaths(t)) {
        const SdfNode* n = sdfAt(t, path);
        if (!n || n->isGroup() || path.empty()) continue;
        bool shown = !n->hidden;
        for (size_t i = 1; i < path.size() && shown; ++i) shown = !sdfAt(t, SdfPath(path.begin(), path.begin() + long(i)))->hidden;
        if (!shown) continue;
        PartProbe pr;
        pr.path = path;
        pr.node = n;
        pr.toParent = sdfToTree(t, SdfPath(path.begin(), path.end() - 1)).Inverse();
        pr.toOwn = sdfToTree(t, path).Inverse();
        pr.c = compile(*n);
        out.push_back(std::move(pr));
    }
    return out;
}

// What Push/Pull would move at a point on the surface (sdfRayHit's part, face and normal).
SdfHit hitAt(const std::vector<PartProbe>& probes, const ON_3dPoint& point)
{
    SdfHit hit;
    hit.point = point;
    // The primitive whose own surface is nearest.
    double best = kFar;
    const PartProbe* bestProbe = nullptr;
    for (const PartProbe& pr : probes) {
        const double d = std::abs(evalC(pr.c, apply(pr.toParent, hit.point)));
        if (d < best) best = d, bestProbe = &pr;
    }
    if (!bestProbe) return hit;
    hit.part = bestProbe->path;
    const SdfNode* n = bestProbe->node;
    const ON_3dPoint q = apply(bestProbe->toOwn, hit.point);
    const ON_3dVector& s = n->size;
    auto axisFace = [&](int f) {
        hit.face = f;
        hit.normal = ON_3dVector(0, 0, 0);
        hit.normal[f / 2] = f % 2 ? -1 : 1;
    };
    auto radial = [&](ON_3dVector v) {
        if (!v.Unitize()) return false;
        hit.face = 6;
        hit.normal = v;
        return true;
    };
    switch (n->shape) {
    case SdfShape::Box: {
        double most = -1;
        int f = 0;
        for (int a = 0; a < 3; ++a) {
            const double half = std::max(std::abs(s[a]) / 2, 1e-12);
            const double r = std::abs(q[a]) / half;
            if (r > most) most = r, f = 2 * a + (q[a] < 0 ? 1 : 0);
        }
        axisFace(f);
        break;
    }
    case SdfShape::Sphere:
        radial(q - ON_3dPoint::Origin);
        break;
    case SdfShape::Cylinder:
    case SdfShape::Cone:
    case SdfShape::Capsule: {
        const double h = std::abs(s.z) / 2;
        const double rho = len2(q.x, q.y);
        bool cap;
        if (n->shape == SdfShape::Capsule) {
            cap = std::abs(q.z) > std::max(h - std::abs(s.x), 0.0);
        } else {
            double r = std::abs(s.x);
            if (n->shape == SdfShape::Cone) r += (std::abs(s.y) - r) * std::clamp((q.z + h) / std::max(2 * h, 1e-12), 0.0, 1.0);
            cap = std::abs(std::abs(q.z) - h) < std::abs(rho - r);
        }
        if (cap || !radial(ON_3dVector(q.x, q.y, 0))) axisFace(q.z < 0 ? 5 : 4);
        break;
    }
    case SdfShape::Torus: {
        const double rho = len2(q.x, q.y);
        if (rho > 1e-12) {
            const ON_3dPoint ring(q.x / rho * std::abs(s.x), q.y / rho * std::abs(s.x), 0);
            radial(q - ring);
        }
        break;
    }
    case SdfShape::Extrude: {
        const double top = std::abs(s.z);
        const double side = std::abs(loopsDistance(n->loops, ON_2dPoint(q.x, q.y), false));
        if (std::min(std::abs(q.z), std::abs(q.z - top)) < side) axisFace(std::abs(q.z - top) < std::abs(q.z) ? 4 : 5);
        break;
    }
    default:
        break;
    }
    return hit;
}

}  // namespace

std::vector<SdfHit> sdfHitsAt(const SdfTree& t, const std::vector<ON_3dPoint>& points)
{
    const std::vector<PartProbe> probes = partProbes(t);
    std::vector<SdfHit> out(points.size());
    parallelFor(points.size(), 0, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i) out[i] = hitAt(probes, points[i]);
    });
    return out;
}

std::vector<char> sdfSeenFrom(const SdfTree& t, const std::vector<ON_3dPoint>& points, const ON_3dVector& towards)
{
    std::vector<char> out(points.size(), 1);
    ON_3dVector dir = towards;
    ON_BoundingBox box = sdfBounds(t);
    if (!dir.Unitize() || !box.IsValid() || points.empty()) return out;
    const double diag = std::max(box.Diagonal().Length(), 1e-9);
    grow(box, diag * 0.01);
    const Compiled c = compile(t.root);
    const double minStep = diag * 2e-4, lift = diag * 0.015;
    parallelFor(points.size(), 0, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i) {
            // From just off the surface towards the viewer until out of the shape's box: anything inside on the way hides it.
            double tt = lift;
            for (int k = 0; k < 2000; ++k) {
                const ON_3dPoint q = points[i] + tt * dir;
                if (!box.IsPointIn(q)) break;
                const double d = evalC(c, q);
                if (d <= 0) {
                    out[i] = 0;
                    break;
                }
                tt += std::max(d * 0.9, minStep);
            }
        }
    });
    return out;
}

// ---------------------------------------------------------------- edits

bool sdfPushPull(SdfTree& t, const SdfPath& part, int face, const ON_3dVector& normal, double distance, double minSide)
{
    SdfNode* n = sdfAt(t, part);
    if (!n || part.empty() || face < 0 || face > 6) return false;
    if (n->shape == SdfShape::Box) return face < 6 && sdfPushPull(t, part, face, distance, minSide);
    ON_3dVector dir = normal;
    if (face < 6) dir = ON_3dVector(0, 0, face == 4 ? 1 : face == 5 ? -1 : 0);
    if (!dir.Unitize()) return false;
    // The distance in the part's own space (it may be scaled).
    const double sigma = std::max((sdfToTree(t, part) * dir).Length(), 1e-12);
    const double d = distance / sigma, least = minSide / sigma;
    ON_3dVector& s = n->size;
    auto shift = [&](const ON_3dVector& v) { n->xform = n->xform * ON_Xform::TranslationTransformation(v); };
    const bool round = n->shape == SdfShape::Cylinder || n->shape == SdfShape::Capsule || n->shape == SdfShape::Cone;
    if (face == 4 || face == 5) {
        if (!round && n->shape != SdfShape::Extrude) return false;
        const double len = std::abs(s.z);
        const double shortest = n->shape == SdfShape::Capsule ? 2 * std::abs(s.x) + least : least;
        const double grown = std::max(shortest, len + d) - len;
        s.z = len + grown;
        // A centred part moves by half (the other end stays); an extrusion (from z = 0 up) moves only at its bottom.
        if (n->shape == SdfShape::Extrude) {
            if (face == 5) shift(ON_3dVector(0, 0, -grown));
        } else {
            shift(ON_3dVector(0, 0, face == 4 ? grown / 2 : -grown / 2));
        }
        return true;
    }
    if (face != 6) return false;
    switch (n->shape) {
    case SdfShape::Sphere: {
        const double r = std::abs(s.x), grown = std::max(least, r + d / 2) - r;
        s = ON_3dVector(r + grown, r + grown, r + grown);
        shift(grown * dir);
        return true;
    }
    case SdfShape::Cylinder:
    case SdfShape::Capsule:
    case SdfShape::Cone: {
        ON_3dVector side(dir.x, dir.y, 0);
        if (!side.Unitize()) return false;
        const double r = std::abs(s.x), grown = std::max(least, r + d / 2) - r;
        s.x = r + grown;
        if (n->shape == SdfShape::Cone && std::abs(s.y) > 0) s.y = std::max(least, std::abs(s.y) + grown);
        if (n->shape == SdfShape::Capsule) s.z = std::max(std::abs(s.z), 2 * s.x);
        else if (n->shape == SdfShape::Cylinder) s.y = s.x;
        shift(grown * side);
        return true;
    }
    case SdfShape::Torus:
        s.y = std::max(least, std::abs(s.y) + d);
        return true;
    default:
        return false;
    }
}

bool sdfPushPull(SdfTree& t, const SdfPath& part, int face, double distance, double minSide)
{
    SdfNode* n = sdfAt(t, part);
    if (!n || part.empty() || n->shape != SdfShape::Box || face < 0 || face > 5) return false;
    const int a = face / 2;
    const double sign = face % 2 ? -1.0 : 1.0;
    // The face's normal in the tree's space: the part's axis' length there scales the distance into its own space.
    const ON_Xform toTree = sdfToTree(t, part);
    ON_3dVector axis(0, 0, 0);
    axis[a] = 1;
    const double sigma = std::max((toTree * axis).Length(), 1e-12);
    const double side = std::abs(n->size[a]);
    const double newSide = std::max(minSide / sigma, side + distance / sigma);
    const double delta = newSide - side;
    n->size[a] = newSide;
    ON_3dVector shift(0, 0, 0);
    shift[a] = sign * delta / 2;
    n->xform = n->xform * ON_Xform::TranslationTransformation(shift);
    return true;
}

std::optional<SdfPath> sdfRemove(SdfTree& t, const SdfPath& p)
{
    if (p.empty()) return std::nullopt;
    SdfNode* parent = sdfAt(t, SdfPath(p.begin(), p.end() - 1));
    if (!parent || size_t(p.back()) >= parent->children.size()) return std::nullopt;
    parent->children.erase(parent->children.begin() + p.back());
    SdfPath sel(p.begin(), p.end() - 1);
    if (!parent->children.empty()) sel.push_back(std::min(p.back(), int(parent->children.size()) - 1));
    return sel;
}

std::optional<SdfPath> sdfDuplicate(SdfTree& t, const SdfPath& p)
{
    if (p.empty()) return std::nullopt;
    SdfNode* parent = sdfAt(t, SdfPath(p.begin(), p.end() - 1));
    if (!parent || size_t(p.back()) >= parent->children.size()) return std::nullopt;
    SdfNode copy = parent->children[size_t(p.back())];
    copy.name += " copy";
    parent->children.insert(parent->children.begin() + p.back() + 1, std::move(copy));
    SdfPath q = p;
    ++q.back();
    return q;
}

std::optional<SdfPath> sdfMove(SdfTree& t, const SdfPath& p, int by)
{
    if (p.empty()) return std::nullopt;
    SdfNode* parent = sdfAt(t, SdfPath(p.begin(), p.end() - 1));
    if (!parent) return std::nullopt;
    const int to = p.back() + by;
    if (to < 0 || size_t(to) >= parent->children.size() || size_t(p.back()) >= parent->children.size()) return std::nullopt;
    std::swap(parent->children[size_t(p.back())], parent->children[size_t(to)]);
    SdfPath q = p;
    q.back() = to;
    return q;
}

std::optional<SdfPath> sdfGroup(SdfTree& t, const SdfPath& p)
{
    if (p.empty()) return std::nullopt;
    SdfNode* n = sdfAt(t, p);
    if (!n) return std::nullopt;
    SdfNode g;
    g.shape = SdfShape::Group;
    g.name = "Group";
    g.op = n->op, g.blend = n->blend, g.depth = n->depth;
    SdfNode inner = std::move(*n);
    inner.op = SdfOp::Union, inner.blend = 0;
    g.children.push_back(std::move(inner));
    *n = std::move(g);
    return p;
}

SdfPath sdfInsert(SdfTree& t, const SdfPath& after, SdfNode part)
{
    SdfNode* at = sdfAt(t, after);
    if (!at) at = &t.root;
    if (at->isGroup() || after.empty()) {
        at->children.push_back(std::move(part));
        SdfPath q = sdfAt(t, after) ? after : SdfPath{};
        q.push_back(int(at->children.size()) - 1);
        return q;
    }
    SdfNode* parent = sdfAt(t, SdfPath(after.begin(), after.end() - 1));
    parent->children.insert(parent->children.begin() + after.back() + 1, std::move(part));
    SdfPath q = after;
    ++q.back();
    return q;
}

int sdfPartCount(const SdfTree& t)
{
    std::function<int(const SdfNode&)> count = [&](const SdfNode& n) {
        if (n.hidden) return 0;
        if (!n.isGroup()) return 1;
        int c = 0;
        for (const SdfNode& k : n.children) c += count(k);
        return c;
    };
    return count(t.root);
}

// ---------------------------------------------------------------- from objects

std::shared_ptr<const ScalarGrid> sdfFieldFromMeshes(const std::vector<const ON_Mesh*>& meshes, int cells, std::string* why,
                                                     const std::function<bool(double)>& progress)
{
    TriangleTree tree(trianglesOfMeshes(meshes));
    if (tree.empty()) {
        if (why) *why = tr("There is no surface to sample.");
        return nullptr;
    }
    SolidFieldSettings s;
    s.cells = std::clamp(cells, 8, 400);
    ScalarGrid g = solidSignedDistance(tree, s, progress);
    if (g.count() == 0) {
        if (why) *why = tr("Cancelled.");
        return nullptr;
    }
    for (float& v : g.v) v = -v;  // negative inside
    return std::make_shared<const ScalarGrid>(std::move(g));
}

std::shared_ptr<const ScalarGrid> sdfShellFieldFromMeshes(const std::vector<const ON_Mesh*>& meshes, int cells, double thickness,
                                                          std::string* why)
{
    TriangleTree tree(trianglesOfMeshes(meshes));
    if (tree.empty() || !(thickness > 0)) {
        if (why) *why = tree.empty() ? tr("There is no surface to sample.") : tr("Thickness must be more than zero.");
        return nullptr;
    }
    ON_BoundingBox box = tree.box();
    box.m_min -= ON_3dVector(1, 1, 1) * thickness;
    box.m_max += ON_3dVector(1, 1, 1) * thickness;
    const double h = gridStepFor(box, std::clamp(cells, 8, 400));
    ScalarGrid g = ScalarGrid::over(box, h, 3 * h);
    const size_t n = g.count();
    const double half = 0.5 * thickness;
    std::atomic<size_t> next{0};
    auto work = [&] {
        for (size_t i; (i = next.fetch_add(4096)) < n;)
            for (size_t j = i; j < std::min(n, i + 4096); ++j) g.v[j] = float(tree.nearest(g.node(j)).distance - half);
    };
    const unsigned nt = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (unsigned k = 0; k < nt; ++k) pool.emplace_back(work);
    for (auto& t : pool) t.join();
    return std::make_shared<const ScalarGrid>(std::move(g));
}

// ---------------------------------------------------------------- card SDF-DISP: sampled parts as far as the blends reach

namespace {

// The largest seam radius in the tree (any part's blend), in the tree's space.
double largestBlend(const SdfNode& n)
{
    double k = n.hidden ? 0 : std::max(n.blend, 0.0);
    for (const SdfNode& c : n.children) k = std::max(k, largestBlend(c));
    return k;
}

// How far a sampled grid reaches past its source's box on its nearest side (own space); 3 steps when unknown.
double gridRoom(const SdfNode& n)
{
    const ScalarGrid& g = *n.field;
    if (!n.source) return 3 * g.h;
    const ON_BoundingBox b = n.source->BoundingBox();
    if (!b.IsValid()) return 3 * g.h;
    const ON_3dPoint lo = g.origin, hi = g.node(g.nx - 1, g.ny - 1, g.nz - 1);
    return std::min({b.m_min.x - lo.x, b.m_min.y - lo.y, b.m_min.z - lo.z, hi.x - b.m_max.x, hi.y - b.m_max.y,
                     hi.z - b.m_max.z});
}

std::string fitNum(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.3g", std::abs(v) < 1e-12 ? 0.0 : v);
    return buf;
}

constexpr size_t kMaxGrownNodes = size_t(12) << 20;  // 48 MB of floats a part at most

}  // namespace

double sdfBlendReach(const SdfTree& t) { return 1.25 * largestBlend(t.root); }

double sdfFieldNeededRoom(const SdfNode& n, double reach, double scale)
{
    if (n.shape != SdfShape::Field || !n.field || n.field->count() == 0) return 0;
    return reach / std::max(scale, 1e-12) + 2 * n.field->h;
}

SdfFieldFit sdfFitFieldsToBlends(SdfTree& t, bool resample)
{
    SdfFieldFit fit;
    const double reach = sdfBlendReach(t);
    if (!(reach > 0)) return fit;
    const auto t0 = std::chrono::steady_clock::now();
    std::function<void(SdfNode&, double)> walk = [&](SdfNode& n, double scale) {
        if (n.hidden) return;
        const double s = scale * xformScale(n.xform);
        if (n.isGroup()) {
            for (SdfNode& c : n.children) walk(c, s);
            return;
        }
        if (n.shape != SdfShape::Field || !n.field || n.field->count() == 0) return;
        const ScalarGrid& g = *n.field;
        const double need = sdfFieldNeededRoom(n, reach, s), room = gridRoom(n);
        if (room >= need - 0.25 * g.h) return;
        if (!n.source || !resample) {
            if (!n.source)
                fit.notes.push_back(tr("%1: the blend (%2) reaches %3 past the part, its sampled grid only %4 (no original "
                                       "object to sample again): the seam may look cut there. Use a smaller Blend, or "
                                       "sample the object again with SDFFromObjects.",
                                       n.name, fitNum(largestBlend(t.root)), fitNum(need * s), fitNum(std::max(room, 0.0) * s)));
            else
                fit.short_ = true;
            return;
        }
        const ON_Mesh m = meshForRemesh(*n.source);
        // Triangles of no area left out (as card 54D's redistance): their nearest point can come out off the triangle.
        std::vector<Triangle3> tris = trianglesOfMeshes({&m});
        const double tiny = 1e-8 * g.h * g.h;
        tris.erase(std::remove_if(tris.begin(), tris.end(),
                                  [tiny](const Triangle3& q) { return ON_CrossProduct(q[1] - q[0], q[2] - q[0]).Length() < tiny; }),
                   tris.end());
        TriangleTree tree(std::move(tris));
        if (tree.empty()) return;
        // The same step, more room, held to a size: when it would not fit, as much room as fits (and say so).
        const ON_BoundingBox b = tree.box();
        auto nodesFor = [&](double pad) {
            const ON_3dVector d = b.Diagonal();
            return (std::ceil((d.x + 2 * pad) / g.h) + 1) * (std::ceil((d.y + 2 * pad) / g.h) + 1) *
                   (std::ceil((d.z + 2 * pad) / g.h) + 1);
        };
        double pad = need + g.h;
        if (nodesFor(pad) > double(kMaxGrownNodes)) {
            double lo = 3 * g.h, hi = pad;
            for (int i = 0; i < 40; ++i) {
                const double mid = 0.5 * (lo + hi);
                (nodesFor(mid) > double(kMaxGrownNodes) ? hi : lo) = mid;
            }
            pad = lo;
            fit.notes.push_back(tr("%1: the blend reaches %2 past the part; its grid was grown only %3 (more would take too "
                                   "much memory): the seam may look cut beyond that. Use a smaller Blend, or a lower Cells.",
                                   n.name, fitNum(need * s), fitNum(pad * s)));
        }
        SolidFieldSettings st;
        st.h = g.h;
        st.pad = pad;
        ScalarGrid ng = solidSignedDistance(tree, st);
        if (ng.count() == 0) return;
        // Exact distances as far as the blends reach (the distance transform's further out are a step or two out and
        // bumpy: a seam drawn through them looks dimpled), the sign from the winding number already worked out.
        const double band = std::min(pad, need) + g.h;
        const size_t N = ng.count();
        std::atomic<size_t> next{0};
        auto work = [&] {
            for (size_t i; (i = next.fetch_add(2048)) < N;)
                for (size_t j = i; j < std::min(N, i + 2048); ++j) {
                    // solidSignedDistance gives positive inside (turned below); the sign kept, the size made exact.
                    const float v = ng.v[j];
                    if (std::abs(v) > band + 2 * g.h || std::abs(v) <= 2 * g.h) continue;
                    const double e = tree.nearest(ng.node(j), band + 2 * g.h).distance;
                    if (e < 1e29) ng.v[j] = float(v > 0 ? e : -e);
                }
        };
        const unsigned nt = std::max(1u, std::thread::hardware_concurrency());
        std::vector<std::thread> pool;
        for (unsigned k = 0; k < nt; ++k) pool.emplace_back(work);
        for (auto& th : pool) th.join();
        for (float& v : ng.v) v = -v;  // negative inside
        fit.nodesBefore += g.count();
        fit.nodesAfter += ng.count();
        n.field = std::make_shared<const ScalarGrid>(std::move(ng));
        ++fit.grown;
    };
    walk(t.root, 1.0);
    fit.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return fit;
}

// ---------------------------------------------------------------- card 54A: SdfField

struct SdfField::Impl {
    const SdfTree* tree = nullptr;
    Compiled c;
    std::vector<SdfLeaf> leaves;
    std::vector<const Compiled*> leafNodes;  // each leaf's compiled node
    LeafDistances own;
    std::function<double(const ON_3dPoint&)> region;  // card 54B
};

namespace {

// The copies a node's fold modifiers make of what is inside it (own space -> the space before the folds).
std::vector<ON_Xform> foldCopies(const SdfNode& n)
{
    std::vector<ON_Xform> copies{ON_Xform::IdentityTransformation};
    for (const SdfModifier& m : n.mods) {
        if (!sdfModIsDomain(m.kind)) continue;
        std::vector<ON_Xform> step;
        switch (m.kind) {
        case SdfModKind::Repeat: {
            const int ax = std::clamp(m.axis, 0, 2);
            const int count = std::abs(m.a) > 1e-12 ? std::max(m.count, 1) : 1;
            for (int i = 0; i < count; ++i) {
                ON_3dVector v(0, 0, 0);
                v[ax] = m.a * i;
                step.push_back(ON_Xform::TranslationTransformation(v));
            }
            break;
        }
        case SdfModKind::RadialRepeat:
            for (int i = 0; i < std::max(m.count, 1); ++i) {
                ON_Xform r;
                r.Rotation(2 * ON_PI * i / std::max(m.count, 1), ON_3dVector::ZAxis, ON_3dPoint::Origin);
                step.push_back(r);
            }
            break;
        case SdfModKind::Mirror: {
            ON_Xform r = ON_Xform::IdentityTransformation;
            r.m_xform[std::clamp(m.axis, 0, 2)][std::clamp(m.axis, 0, 2)] = -1;
            step = {ON_Xform::IdentityTransformation, r};
            break;
        }
        default:
            step = {ON_Xform::IdentityTransformation};  // Twist, Bend, Taper: the part is not kept exactly anyway
            break;
        }
        std::vector<ON_Xform> next;
        for (const ON_Xform& a : copies)
            for (const ON_Xform& b : step) next.push_back(a * b);
        copies = std::move(next);
        if (copies.size() > 4096) copies.resize(4096);
    }
    return copies;
}

void collectLeaves(const Compiled& c, const SdfPath& path, const std::vector<ON_Xform>& parentCopies, bool negated,
                   const std::string& inexactAbove, bool first, std::vector<SdfLeaf>& out, std::vector<const Compiled*>& nodes)
{
    const SdfNode& n = *c.n;
    std::vector<ON_Xform> mine;
    const std::vector<ON_Xform> folds = foldCopies(n);
    for (const ON_Xform& p : parentCopies)
        for (const ON_Xform& f : folds) mine.push_back(p * n.xform * f);
    const bool neg = negated != (!first && n.op == SdfOp::Subtract);
    std::string why = inexactAbove.empty() ? inexactShapeWhy(n) : inexactAbove;
    if (why.empty() && !first && (n.op == SdfOp::Push || n.op == SdfOp::Emboss || n.op == SdfOp::Deboss))
        why = std::string(sdfOpName(n.op)) + " (where it acts is converted)";
    if (n.isGroup()) {
        // A group's own non-exact modifier makes everything in it converted; a push etc. group only its own effect.
        const std::string down = inexactAbove.empty() ? inexactShapeWhy(n) : inexactAbove;
        for (size_t i = 0; i < c.kids.size(); ++i) {
            const Compiled& k = c.kids[i];
            // Its index among all the children (hidden ones count in paths).
            int index = 0;
            for (size_t j = 0; j < n.children.size(); ++j)
                if (&n.children[j] == k.n) index = int(j);
            SdfPath p = path;
            p.push_back(index);
            collectLeaves(k, p, mine, neg, down, i == 0, out, nodes);
        }
        return;
    }
    SdfLeaf l;
    l.path = path;
    l.node = &n;
    l.why = why;
    l.exact = why.empty() && n.shape != SdfShape::Group;
    l.copies = std::move(mine);
    l.negated = neg;
    out.push_back(std::move(l));
    nodes.push_back(&c);
}

}  // namespace

std::vector<ON_Xform> sdfFoldCopies(const SdfNode& n) { return foldCopies(n); }

namespace {

bool uniformScale(const ON_Xform& x)
{
    const ON_3dVector a(x.m_xform[0][0], x.m_xform[1][0], x.m_xform[2][0]), b(x.m_xform[0][1], x.m_xform[1][1], x.m_xform[2][1]),
        c(x.m_xform[0][2], x.m_xform[1][2], x.m_xform[2][2]);
    const double la = a.Length(), tol = 1e-9 * std::max(la, 1e-12);
    return std::abs(b.Length() - la) <= tol && std::abs(c.Length() - la) <= tol && std::abs(a * b) <= tol * la &&
           std::abs(a * c) <= tol * la && std::abs(b * c) <= tol * la;
}

// Marks the parts whose value never falls below their box's distance (minus a margin): true distances or larger, kept
// exactly, folds only from Repeat / RadialRepeat / Mirror (the nearest copy), uniform scale. Returns whether `c` is such
// a part and how far below its box's distance its value can fall (the round seams inside it lower it by k / 4 each).
bool markCulls(Compiled& c, const LeafDistances& own, double& margin)
{
    const SdfNode& n = *c.n;
    bool ok = !c.inexact && uniformScale(n.xform);
    for (const SdfModifier* m : c.domain)
        ok = ok && (m->kind == SdfModKind::Repeat || m->kind == SdfModKind::RadialRepeat || m->kind == SdfModKind::Mirror);
    for (const SdfModifier* m : c.distance) ok = ok && m->kind == SdfModKind::Round;
    margin = 0;
    if (n.isGroup()) {
        bool first = true;
        for (Compiled& k : c.kids) {
            double km = 0;
            const bool kok = markCulls(k, own, km);
            k.canCull = false;
            if (kok) {
                const Bounds kb = boundsOf(*k.n);
                if (!kb.endless && kb.box.IsValid())
                    k.canCull = true, k.cullBox = kb.box, k.cullMargin = km + 1e-9 * kb.box.Diagonal().Length();
            }
            const SdfOp op = first ? SdfOp::Union : k.n->op;
            first = false;
            if (op != SdfOp::Union && op != SdfOp::Subtract && op != SdfOp::Intersect) ok = false;
            if (k.n->blend > 0 && k.n->blendStyle != SdfBlendStyle::Round) ok = false;
            ok = ok && kok;
            margin += km + std::max(k.n->blend, 0.0) / 4;
        }
        return ok;
    }
    switch (n.shape) {
    case SdfShape::Sphere:
    case SdfShape::Box:
    case SdfShape::Cylinder:
    case SdfShape::Capsule:
    case SdfShape::Torus:
    case SdfShape::Cone:
    case SdfShape::Extrude:
    case SdfShape::Revolve:
        return ok;
    case SdfShape::Field:  // only with the source's own true distance
        return ok && c.leaf >= 0 && size_t(c.leaf) < own.size() && bool(own[size_t(c.leaf)]);
    default:
        return false;
    }
}

}  // namespace

void SdfField::prepareCulling()
{
    double margin = 0;
    markCulls(m->c, m->own, margin);
}

SdfField::SdfField(const SdfTree& t) : m(std::make_unique<Impl>())
{
    m->tree = &t;
    int leaves = 0;
    m->c = compile(t.root, &leaves);
    collectLeaves(m->c, {}, {ON_Xform::IdentityTransformation}, false, {}, true, m->leaves, m->leafNodes);
    m->own.resize(m->leaves.size());
    prepareCulling();
}

SdfField::~SdfField() = default;

const SdfTree& SdfField::tree() const { return *m->tree; }
const std::vector<SdfLeaf>& SdfField::leaves() const { return m->leaves; }

void SdfField::setLeafDistance(int leaf, std::function<double(const ON_3dPoint&)> distance)
{
    if (leaf >= 0 && size_t(leaf) < m->own.size()) m->own[size_t(leaf)] = std::move(distance);
    prepareCulling();
}

double SdfField::distance(const ON_3dPoint& p) const { return m->region ? tagged(p).d : evalTagged(m->c, p, &m->own).d; }

SdfTag SdfField::tagged(const ON_3dPoint& p) const
{
    if (!m->region) return evalTagged(m->c, p, &m->own);
    // Card 54B: the base (leaf 0) alone where the region's weight is 0, the whole tree where it is 1.
    const double w = std::clamp(m->region(p), 0.0, 1.0);
    SdfTag base;
    base.d = leafDistance(0, 0, p);
    base.leaf = 0;
    if (w <= 0) return base;
    const SdfTag t = evalTagged(m->c, p, &m->own);
    if (w >= 1 || t.d == base.d) return t;
    SdfTag r;
    r.d = base.d + w * (t.d - base.d);
    r.band = true;
    return r;
}

void SdfField::setRegion(std::function<double(const ON_3dPoint&)> w) { m->region = std::move(w); }

ON_3dVector SdfField::gradient(const ON_3dPoint& p, double e) const
{
    return ON_3dVector(distance(p + ON_3dVector(e, 0, 0)) - distance(p - ON_3dVector(e, 0, 0)),
                       distance(p + ON_3dVector(0, e, 0)) - distance(p - ON_3dVector(0, e, 0)),
                       distance(p + ON_3dVector(0, 0, e)) - distance(p - ON_3dVector(0, 0, e))) /
           (2 * e);
}

double SdfField::leafDistance(int leaf, int copy, const ON_3dPoint& p) const
{
    if (leaf < 0 || size_t(leaf) >= m->leaves.size()) return kFar;
    const SdfLeaf& l = m->leaves[size_t(leaf)];
    if (copy < 0 || size_t(copy) >= l.copies.size()) return kFar;
    const ON_3dPoint q = apply(l.copies[size_t(copy)].Inverse(), p);
    const Compiled& c = *m->leafNodes[size_t(leaf)];
    double d = m->own[size_t(leaf)] ? m->own[size_t(leaf)](q) : shapeDistance(*c.n, q);
    d = distanceMods(c, d, q);
    return d * xformScale(l.copies[size_t(copy)]);
}

ON_Mesh sdfMeshInBox(const SdfField& f, const ON_BoundingBox& box, double h, int threads,
                     const std::function<bool(const ON_3dPoint&)>& where)
{
    if (!box.IsValid() || !(h > 0)) return {};
    ScalarGrid g = ScalarGrid::over(box, h, 0);
    if (g.count() == 0 || g.count() > 120'000'000) return {};
    // Blocks of 8 x 8 x 8 nodes: where the field at a block's middle is further from the surface than the block reaches
    // (with room to spare: blends and mods bend the distance a little), no surface crosses it and every node takes that
    // value. Only the blocks near the surface are worked out node by node.
    constexpr size_t B = 8;
    const size_t bx = (g.nx + B - 1) / B, by = (g.ny + B - 1) / B, bz = (g.nz + B - 1) / B;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    parallelFor(bx * by * bz, threads, [&](size_t b0, size_t b1) {
        for (size_t b = b0; b < b1; ++b) {
            const size_t i0 = (b % bx) * B, j0 = ((b / bx) % by) * B, k0 = (b / (bx * by)) * B;
            const size_t i1 = std::min(i0 + B, g.nx), j1 = std::min(j0 + B, g.ny), k1 = std::min(k0 + B, g.nz);
            const ON_3dPoint lo = g.node(i0, j0, k0), hi = g.node(i1 - 1, j1 - 1, k1 - 1);
            const double reach = 0.5 * lo.DistanceTo(hi);
            const double dm = f.distance(0.5 * (lo + hi));
            const bool far = std::abs(dm) > 1.5 * reach + 2 * h;
            for (size_t k = k0; k < k1; ++k)
                for (size_t j = j0; j < j1; ++j)
                    for (size_t i = i0; i < i1; ++i) {
                        const ON_3dPoint p = g.node(i, j, k);
                        float& v = g.v[g.at(i, j, k)];
                        if (where && !where(p)) v = nan;
                        else v = far ? -float(dm) : -float(f.distance(p));
                    }
        }
    });
    return dualContourWith(g, [&f](const ON_3dPoint& p) { return f.distance(p); }, threads);
}

// ---------------------------------------------------------------- SDFEdit's state

SdfEditState& sdfEditStateMutable()
{
    static SdfEditState s;
    return s;
}

const SdfEditState& sdfEditState() { return sdfEditStateMutable(); }

}  // namespace dn
