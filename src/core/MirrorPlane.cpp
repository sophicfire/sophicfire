// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE2: an object's mirror plane wherever it stands. See MirrorPlane.h.

#include "core/MirrorPlane.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <unordered_map>

namespace dn {

namespace {

std::string fmt(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.5g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}

// The eigenvectors of a symmetric 3x3 matrix (Jacobi), sorted by eigenvalue, largest first.
std::array<ON_3dVector, 3> eigenvectors(double a[3][3])
{
    double v[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int sweep = 0; sweep < 50; ++sweep) {
        double off = std::abs(a[0][1]) + std::abs(a[0][2]) + std::abs(a[1][2]);
        if (off < 1e-15 * (std::abs(a[0][0]) + std::abs(a[1][1]) + std::abs(a[2][2]) + 1e-300)) break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                if (std::abs(a[p][q]) < 1e-300) continue;
                const double th = 0.5 * (a[q][q] - a[p][p]) / a[p][q];
                const double t = (th >= 0 ? 1 : -1) / (std::abs(th) + std::sqrt(th * th + 1));
                const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 3; ++k) {
                    const double akp = a[k][p], akq = a[k][q];
                    a[k][p] = c * akp - s * akq, a[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double apk = a[p][k], aqk = a[q][k];
                    a[p][k] = c * apk - s * aqk, a[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double vkp = v[k][p], vkq = v[k][q];
                    v[k][p] = c * vkp - s * vkq, v[k][q] = s * vkp + c * vkq;
                }
            }
    }
    std::array<int, 3> order = {0, 1, 2};
    std::sort(order.begin(), order.end(), [&](int x, int y) { return a[x][x] > a[y][y]; });
    std::array<ON_3dVector, 3> out;
    for (int i = 0; i < 3; ++i) {
        out[size_t(i)] = ON_3dVector(v[0][order[size_t(i)]], v[1][order[size_t(i)]], v[2][order[size_t(i)]]);
        out[size_t(i)].Unitize();
    }
    return out;
}

ON_3dPoint centroid(const std::vector<ON_3dPoint>& pts)
{
    ON_3dPoint c(0, 0, 0);
    for (const auto& p : pts) c += p;
    return pts.empty() ? c : c / double(pts.size());
}

// The object's own directions: the horizontal principal ones (minor first: across a car), then the 3D ones.
std::vector<ON_3dVector> ownDirections(const std::vector<ON_3dPoint>& pts)
{
    std::vector<ON_3dVector> out;
    if (pts.size() < 3) return out;
    const ON_3dPoint c = centroid(pts);
    double sxx = 0, syy = 0, sxy = 0;
    double m[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    for (const auto& p : pts) {
        const ON_3dVector d = p - c;
        sxx += d.x * d.x, syy += d.y * d.y, sxy += d.x * d.y;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) m[i][j] += d[i] * d[j];
    }
    const double th = 0.5 * std::atan2(2 * sxy, sxx - syy);  // the major horizontal direction
    out.emplace_back(-std::sin(th), std::cos(th), 0);         // across it first
    out.emplace_back(std::cos(th), std::sin(th), 0);
    const auto ev = eigenvectors(m);
    for (int i = 2; i >= 0; --i) out.push_back(ev[size_t(i)]);
    return out;
}

ON_Interval along(const std::vector<ON_3dPoint>& pts, const ON_3dVector& n)
{
    double lo = 1e300, hi = -1e300;
    for (const auto& p : pts) {
        const double d = ON_3dVector(p) * n;
        lo = std::min(lo, d), hi = std::max(hi, d);
    }
    return ON_Interval(lo, hi);
}

int worldAxisOf(const ON_3dVector& n)
{
    for (int k = 0; k < 3; ++k)
        if (std::abs(n[k]) > 1 - 1e-9) return k;
    return -1;
}

MirrorPlane planeOf(const ON_3dVector& n0, double offset)
{
    MirrorPlane m;
    ON_3dVector n = n0;
    n.Unitize();
    const int k = worldAxisOf(n);
    if (k >= 0) {
        n = ON_3dVector(0, 0, 0);
        n[k] = 1;
        if (n0[k] < 0) offset = -offset;
    }
    m.normal = n, m.axis = k, m.origin = ON_3dPoint(offset * n);
    return m;
}

bool sameDirection(const ON_3dVector& a, const ON_3dVector& b) { return std::abs(a * b) > std::cos(1.0 * ON_PI / 180.0); }

}  // namespace

bool MirrorPlane::world(double tol) const { return axis >= 0 && std::abs(origin[axis]) <= tol; }

std::string MirrorPlane::words() const
{
    if (axis >= 0) return std::string(1, char('x' + axis)) + " = " + fmt(origin[axis]);
    // The world axis it is nearest, and how far it is turned from it.
    int k = 0;
    for (int i = 1; i < 3; ++i)
        if (std::abs(normal[i]) > std::abs(normal[k])) k = i;
    const double deg = std::acos(std::clamp(std::abs(normal[k]), 0.0, 1.0)) * 180.0 / ON_PI;
    return "the plane through " + fmt(origin.x) + "," + fmt(origin.y) + "," + fmt(origin.z) + " with normal " + fmt(normal.x) + "," + fmt(normal.y) + "," +
           fmt(normal.z) + " (turned " + fmt(deg) + " degrees from " + std::string(1, char('x' + k)) + ")";
}

double mirrorMiss(const std::vector<ON_3dPoint>& pts, const MirrorPlane& plane, double limit)
{
    if (pts.empty()) return 0;
    ON_BoundingBox box;
    for (const auto& p : pts) box.Set(p, box.IsValid());
    const double h = std::max({limit, box.Diagonal().Length() / 400, 1e-12});
    auto cell = [&](const ON_3dPoint& p) {
        return std::array<std::int64_t, 3>{std::int64_t(std::floor((p.x - box.m_min.x) / h)), std::int64_t(std::floor((p.y - box.m_min.y) / h)),
                                           std::int64_t(std::floor((p.z - box.m_min.z) / h))};
    };
    auto key = [](std::int64_t x, std::int64_t y, std::int64_t z) { return (x * 73856093) ^ (y * 19349663) ^ (z * 83492791); };
    std::unordered_map<std::int64_t, std::vector<int>> grid;
    for (size_t i = 0; i < pts.size(); ++i) {
        const auto c = cell(pts[i]);
        grid[key(c[0], c[1], c[2])].push_back(int(i));
    }
    double worst = 0;
    for (const auto& p : pts) {
        const ON_3dPoint q = plane.reflect(p);
        const auto c = cell(q);
        double best = 1e300;
        for (std::int64_t dx = -1; dx <= 1; ++dx)
            for (std::int64_t dy = -1; dy <= 1; ++dy)
                for (std::int64_t dz = -1; dz <= 1; ++dz) {
                    const auto it = grid.find(key(c[0] + dx, c[1] + dy, c[2] + dz));
                    if (it == grid.end()) continue;
                    for (int j : it->second) best = std::min(best, q.DistanceTo(pts[size_t(j)]));
                }
        if (best > limit) return std::max(best, limit * 1.000001 + 1e-300);
        worst = std::max(worst, best);
    }
    return worst;
}

std::vector<MirrorPlane> mirrorCandidates(const std::vector<ON_3dPoint>& pts, int onlyAxis)
{
    std::vector<MirrorPlane> out;
    if (pts.empty()) return out;
    ON_BoundingBox box;
    for (const auto& p : pts) box.Set(p, box.IsValid());
    std::vector<ON_3dVector> dirs;
    // World axes: across the length first (a car is symmetric left to right): the shorter horizontal side, the longer, z.
    const bool xShorter = box.m_max.x - box.m_min.x <= box.m_max.y - box.m_min.y;
    for (int k : {xShorter ? 0 : 1, xShorter ? 1 : 0, 2}) {
        ON_3dVector n(0, 0, 0);
        n[k] = 1;
        dirs.push_back(n);
    }
    for (const auto& d : ownDirections(pts)) dirs.push_back(d);
    std::vector<ON_3dVector> kept;
    for (const auto& d : dirs) {
        if (onlyAxis >= 0 && worldAxisOf(d) != onlyAxis) continue;
        if (std::any_of(kept.begin(), kept.end(), [&](const ON_3dVector& k) { return sameDirection(k, d); })) continue;
        kept.push_back(d);
    }
    // Through 0 first for the world axes (as before), then through the middle.
    for (const auto& d : kept)
        if (worldAxisOf(d) >= 0) out.push_back(planeOf(d, 0));
    for (const auto& d : kept) {
        const ON_Interval r = along(pts, d);
        const MirrorPlane m = planeOf(d, r.Mid());
        if (m.axis >= 0 && std::abs(m.origin[m.axis]) < 1e-9 * std::max(1.0, box.Diagonal().Length())) continue;  // the world plane, tried
        out.push_back(m);
    }
    return out;
}

MirrorPlane findMirrorPlane(const std::vector<ON_3dPoint>& pts, const MirrorSearch& how)
{
    MirrorPlane none;
    if (pts.empty()) return none;
    ON_BoundingBox box;
    for (const auto& p : pts) box.Set(p, box.IsValid());
    const double diag = std::max(box.Diagonal().Length(), 1e-9);
    const double eps = how.halfTol * diag;
    // ---- a whole one, symmetric about the plane: looked for first (card CAGE2: a whole body with an open bottom or an
    // end cut square has open edges on a plane at its box's side too, which is no mirror plane).
    auto wholeOne = [&]() {
        MirrorPlane best;
        if (!how.wholeToo || pts.size() > how.maxPoints) return best;
        const double tol = how.wholeTol * diag;
        for (MirrorPlane m : mirrorCandidates(pts, how.onlyAxis)) {
            const double miss = mirrorMiss(pts, m, tol);
            if (miss > tol) continue;
            if (best.found && !(miss < 0.5 * best.error)) continue;
            m.found = true, m.error = miss;
            best = m;
            if (miss <= 1e-6 * diag) break;  // exact: no need to look on
        }
        return best;
    };
    if (MirrorPlane w = wholeOne(); w.found) return w;
    // ---- a half model: all on one side of the plane, open edges on it.
    std::vector<ON_3dPoint> openPts;
    for (const auto& [a, b] : how.openEdges) openPts.push_back(a), openPts.push_back(b);
    auto halfOn = [&](const MirrorPlane& m, double& err) {
        double lo = 1e300, hi = -1e300;
        for (const auto& p : pts) {
            const double d = m.dist(p);
            lo = std::min(lo, d), hi = std::max(hi, d);
        }
        if (!(lo >= -eps || hi <= eps)) return false;
        bool any = false;
        err = 0;
        for (const auto& [a, b] : how.openEdges)
            if (std::abs(m.dist(a)) <= eps && std::abs(m.dist(b)) <= eps) any = true, err = std::max({err, std::abs(m.dist(a)), std::abs(m.dist(b))});
        return any;
    };
    if (!how.openEdges.empty()) {
        std::vector<MirrorPlane> tries;
        std::vector<ON_3dVector> dirs;
        for (int k : {1, 0, 2}) {
            ON_3dVector n(0, 0, 0);
            n[k] = 1;
            dirs.push_back(n);
        }
        for (const auto& d : ownDirections(pts)) dirs.push_back(d);
        std::vector<ON_3dVector> kept;
        for (const auto& d : dirs) {
            if (how.onlyAxis >= 0 && worldAxisOf(d) != how.onlyAxis) continue;
            if (std::any_of(kept.begin(), kept.end(), [&](const ON_3dVector& k) { return sameDirection(k, d); })) continue;
            kept.push_back(d);
        }
        for (const auto& d : kept)
            if (worldAxisOf(d) >= 0) tries.push_back(planeOf(d, 0));
        // At the box's sides: across and along first, up last (an open bottom lies on a level plane: no mirror).
        std::stable_sort(kept.begin(), kept.end(), [](const ON_3dVector& x, const ON_3dVector& y) { return std::abs(x.z) < std::abs(y.z); });
        for (const auto& d : kept) {
            const ON_Interval r = along(pts, d);
            for (double o : {r.Min(), r.Max()}) {
                MirrorPlane m = planeOf(d, o);
                tries.push_back(m);
                // Fitted to the open edges' points near it (a turned half model's seam).
                std::vector<ON_3dPoint> near;
                for (const auto& p : openPts)
                    if (std::abs(m.dist(p)) <= 0.03 * diag) near.push_back(p);
                if (near.size() >= 3) {
                    const ON_3dPoint c = centroid(near);
                    double M[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
                    for (const auto& p : near)
                        for (int i = 0; i < 3; ++i)
                            for (int j = 0; j < 3; ++j) M[i][j] += (p - c)[i] * (p - c)[j];
                    ON_3dVector nn = eigenvectors(M)[2];
                    if (nn * d < 0) nn = -nn;
                    if (std::abs(nn * d) > std::cos(20 * ON_PI / 180)) {
                        MirrorPlane f = planeOf(nn, ON_3dVector(c) * nn);
                        f.origin = f.axis >= 0 ? f.origin : c;
                        tries.push_back(f);
                    }
                }
            }
        }
        for (MirrorPlane m : tries) {
            double err = 0;
            if (!halfOn(m, err)) continue;
            m.found = true, m.half = true, m.error = err;
            return m;
        }
    }
    return none;
}

}  // namespace dn
