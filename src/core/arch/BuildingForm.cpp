// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59C: the mass's own surface between two heights, facade by facade (core/arch/BuildingForm.h).
#include "core/arch/BuildingForm.h"

#include "core/EdgeRepair.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

#include "core/Meshing.h"
#include "core/SubD.h"
#include "core/arch/Floors.h"

namespace dn::arch::building::form {

namespace {

constexpr double kCornerTurn = 20.0 * ON_PI / 180;  // a vertex turning more than this is a corner

double len(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }

ON_3dPoint lerp(const ON_3dPoint& p, const ON_3dPoint& q, double t) { return ON_3dPoint(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.z + (q.z - p.z) * t); }
Pt lerp2(const Pt& p, const Pt& q, double t) { return Pt(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t); }

// The signed turn at vertex i of a closed ring (left positive).
double turnAt(const Ring& r, size_t i)
{
    const size_t n = r.size();
    const ON_2dVector a = r[i] - r[(i + n - 1) % n], b = r[(i + 1) % n] - r[i];
    if (!(len(a) > 0) || !(len(b) > 0)) return 0;
    return std::atan2(a.x * b.y - a.y * b.x, a * b);
}

std::vector<size_t> cornersOf(const Ring& r)
{
    std::vector<size_t> c;
    for (size_t i = 0; i < r.size(); ++i)
        if (std::fabs(turnAt(r, i)) > kCornerTurn) c.push_back(i);
    return c;
}

// Arc length to each vertex (size n + 1: the last is the whole length).
std::vector<double> cumOf(const Ring& r);

// Card 59C2: where a ring's facades split: its sharp corners (as cornersOf) and its tight rounds (turning more than
// kRoundTurn within kRoundLength of arc: a filleted corner of a box), one vertex each; a smooth run between them, however
// far it turns, is not split.
constexpr double kRoundTurn = 30.0 * ON_PI / 180, kRoundLength = 1.0;  // the length in metres
std::vector<size_t> facadeCorners(const Ring& r, double m)
{
    std::vector<size_t> c = cornersOf(r);
    const size_t n = r.size();
    if (n < 3) return c;
    const auto cum = cumOf(r);
    const double T = cum.back(), w = kRoundLength * m;
    if (!(T > 2 * w)) return c;
    std::vector<double> turn(n), win(n, 0);
    for (size_t i = 0; i < n; ++i) turn[i] = turnAt(r, i);
    auto arc = [&](size_t i, size_t j) {
        double d = std::fabs(cum[i] - cum[j]);
        return std::min(d, T - d);
    };
    for (size_t i = 0; i < n; ++i) {
        double sum = turn[i];
        for (size_t k = 1; k < n; ++k) {
            const size_t j = (i + k) % n;
            if (arc(i, j) > 0.5 * w) break;
            sum += turn[j];
        }
        for (size_t k = 1; k < n; ++k) {
            const size_t j = (i + n - k) % n;
            if (arc(i, j) > 0.5 * w) break;
            sum += turn[j];
        }
        win[i] = std::fabs(sum);
    }
    std::vector<size_t> order;
    for (size_t i = 0; i < n; ++i)
        if (win[i] > kRoundTurn) order.push_back(i);
    if (order.empty()) return c;
    std::sort(order.begin(), order.end(), [&](size_t x, size_t y) { return win[x] > win[y] || (win[x] == win[y] && x < y); });
    std::vector<size_t> all = c;
    for (size_t i : order) {
        bool near = false;
        for (size_t j : all) near = near || arc(i, j) < w;
        if (!near) all.push_back(i);
    }
    std::sort(all.begin(), all.end());
    return all;
}

std::vector<double> cumOf(const Ring& r)
{
    std::vector<double> c{0};
    for (size_t i = 0; i < r.size(); ++i) c.push_back(c.back() + len(r[(i + 1) % r.size()] - r[i]));
    return c;
}

Pt pointAt(const Ring& r, const std::vector<double>& cum, double s)
{
    const double T = cum.back();
    if (!(T > 0)) return r.empty() ? Pt(0, 0) : r[0];
    s = std::fmod(s, T);
    if (s < 0) s += T;
    const size_t i = size_t(std::upper_bound(cum.begin(), cum.end(), s) - cum.begin());
    const size_t k = std::min(i == 0 ? 0 : i - 1, r.size() - 1);
    const double seg = cum[k + 1] - cum[k];
    const double t = seg > 0 ? (s - cum[k]) / seg : 0;
    return lerp2(r[k], r[(k + 1) % r.size()], t);
}

// The nearest point of a ring to p, and its arc length.
Pt closest(const Ring& r, const std::vector<double>& cum, const Pt& p, double* at = nullptr)
{
    double best = 1e300, bs = 0;
    Pt bp = r.empty() ? p : r[0];
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt& a = r[i];
        const Pt& b = r[(i + 1) % r.size()];
        const ON_2dVector d = b - a;
        const double l2 = d * d;
        double t = l2 > 0 ? ((p - a) * d) / l2 : 0;
        t = std::clamp(t, 0.0, 1.0);
        const Pt q = lerp2(a, b, t);
        const double dd = len(p - q);
        if (dd < best) best = dd, bp = q, bs = cum[i] + t * std::sqrt(l2);
    }
    if (at) *at = bs;
    return bp;
}

double arcFrom(const std::vector<double>& cum, size_t i, size_t j)
{
    const double T = cum.back();
    double d = cum[j] - cum[i];
    if (d <= 0) d += T;
    return d;
}

// Where each vertex of `foot` is on `other` (the same ring a little higher).
void correspond(const Ring& foot, const Ring& other, std::vector<Pt>& out)
{
    out.assign(foot.size(), Pt(0, 0));
    const auto cf = cornersOf(foot), co = cornersOf(other);
    const auto cumF = cumOf(foot), cumO = cumOf(other);
    const double size = std::sqrt(std::max(std::fabs(urban::signedArea(foot)), std::fabs(urban::signedArea(other))));
    if (!cf.empty() && cf.size() == co.size()) {
        const size_t n = cf.size();
        double best = 1e300;
        size_t sh = 0;
        for (size_t s = 0; s < n; ++s) {
            double sum = 0;
            for (size_t i = 0; i < n && sum < best; ++i) {
                const ON_2dVector d = foot[cf[i]] - other[co[(i + s) % n]];
                sum += d * d;
            }
            if (sum < best) best = sum, sh = s;
        }
        if (std::sqrt(best / double(n)) < 0.6 * size) {
            for (size_t i = 0; i < n; ++i) {
                const size_t f0 = cf[i], f1 = cf[(i + 1) % n], o0 = co[(i + sh) % n], o1 = co[(i + sh + 1) % n];
                const double Lf = n == 1 ? cumF.back() : arcFrom(cumF, f0, f1), Lo = n == 1 ? cumO.back() : arcFrom(cumO, o0, o1);
                for (size_t j = f0, k = 0; k == 0 || j != f1; j = (j + 1) % foot.size(), ++k) {
                    const double t = Lf > 0 ? (j == f0 ? 0 : arcFrom(cumF, f0, j)) / Lf : 0;
                    out[j] = pointAt(other, cumO, cumO[o0] + t * Lo);
                    if (n == 1 && k + 1 >= foot.size()) break;
                }
            }
            return;
        }
    }
    if (true) {  // no corners, or not the same corners: by length round the ring from the nearest point (the closest-point way folded facades)
        double s0 = 0;
        closest(other, cumO, foot[0], &s0);
        const double Tf = cumF.back(), To = cumO.back();
        for (size_t j = 0; j < foot.size(); ++j) out[j] = pointAt(other, cumO, s0 + (Tf > 0 ? cumF[j] / Tf : 0) * To);
        return;
    }
    for (size_t j = 0; j < foot.size(); ++j) out[j] = closest(other, cumO, foot[j]);
}

struct Level {
    double z = 0;
    std::vector<Ring> rings;
    std::vector<char> hole;
};

Level levelOf(const std::vector<Region>& rs, double z)
{
    Level L;
    L.z = z;
    for (const Region& r : rs) {
        L.rings.push_back(r.outer), L.hole.push_back(0);
        for (const Ring& h : r.holes) L.rings.push_back(h), L.hole.push_back(1);
    }
    return L;
}

// The ring at another height that is the same ring (its kind, near its middle, of a like area); -1 when none.
int matchRing(const Ring& r, bool hole, const Level& L)
{
    const Pt c = urban::centroid(r);
    const double a = std::fabs(urban::signedArea(r));
    int best = -1;
    double bs = 1e300;
    for (size_t i = 0; i < L.rings.size(); ++i) {
        if (bool(L.hole[i]) != hole || L.rings[i].size() < 3) continue;
        const double b = std::fabs(urban::signedArea(L.rings[i]));
        if (!(a > 0) || !(b > 0)) continue;
        const double ratio = b / a;
        if (ratio < 0.15 || ratio > 6.5) continue;
        const double size = std::sqrt(std::max(a, b));
        const double d = len(urban::centroid(L.rings[i]) - c);
        if (d > 0.75 * size) continue;
        const double score = d / size + std::fabs(std::log(ratio));
        if (score < bs) bs = score, best = int(i);
    }
    return best;
}

double bearingOf(const ON_2dVector& out)
{
    double b = std::atan2(out.x, out.y) * 180 / ON_PI;
    if (b < 0) b += 360;
    return b;
}

}  // namespace

std::vector<Region> sections(const std::vector<const ON_Geometry*>& masses, double z, double tol) { return floors::sectionAt(masses, z, tol); }

bool isMassGeometry(const ON_Geometry& g) { return floors::isMass(g); }

std::shared_ptr<const ON_Geometry> cutMesh(const ON_Geometry& g, double m)
{
    if (ON_Mesh::Cast(&g)) return nullptr;
    if (const ON_SubD* sd = ON_SubD::Cast(&g)) return std::make_shared<ON_Mesh>(subdSurfaceMesh(*sd, std::min(4, std::max(3, subdDisplayLevels(*sd)))));
    std::unique_ptr<ON_Brep> own;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b)
        if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) {
            own.reset(e->BrepForm());
            b = own.get();
        }
    if (!b || !b->IsSolid()) return nullptr;
    MeshSettings s;
    // Card 77L: 1.5 degrees (it was 4): a twisted wall's cells cut at a height came out as a zigzag 2 cm deep (each cell is
    // two triangles), which put many points in the plans and moved the core into a corner.
    s.maxDeviation = 0.002 * m, s.maxAngle = 1.5;
    int lost = 0;
    auto mesh = std::make_shared<ON_Mesh>(closedMesh(*b, s, &lost));
    if (lost > 0 || mesh->FaceCount() == 0 || !mesh->IsClosed()) return nullptr;
    return mesh;
}

ON_BoundingBox cutBox(const ON_Geometry& g)
{
    if (const ON_SubD* sd = ON_SubD::Cast(&g)) return subdSurfaceMesh(*sd, std::min(4, std::max(3, subdDisplayLevels(*sd)))).BoundingBox();
    // Card 59G: a polysurface's tight box: a FlowLoft solid's control net reached 11 m under its foot, so its foot was
    // cut in the air ("no plan at its foot", scoring 59E-2).
    // Its tight box was no better (trimmed faces: the caps' planes, a cut blob's surfaces reach past their trims): the
    // box of its edges and of a coarse mesh of its faces (whose vertices lie on the trimmed faces).
    if (const ON_Brep* b = ON_Brep::Cast(&g)) {
        ON_BoundingBox t;
        for (int ei = 0; ei < b->m_E.Count(); ++ei) b->m_E[ei].GetTightBoundingBox(t, t.IsValid());
        MeshSettings ms;
        ms.maxDeviation = std::max(1e-6, g.BoundingBox().Diagonal().Length() / 1000), ms.maxAngle = 15;
        const ON_Mesh m = closedMesh(*b, ms);
        if (m.VertexCount() > 0) t.Union(m.BoundingBox());
        if (t.IsValid()) return t;
    }
    return g.BoundingBox();
}

bool Band::upright() const
{
    for (const RingBand& r : rings)
        for (const Facade& f : r.facades)
            if (f.kind != Facade::Kind::Upright) return false;
    return true;
}

ON_3dPoint Facade::at(double u, double z) const
{
    const size_t K = zs.size(), n = us.size();
    if (K == 0 || n == 0) return ON_3dPoint(a.x + d.x * u, a.y + d.y * u, z);
    auto runAt = [&](size_t k, double uu) {
        if (n == 1) return pts[k][0];
        size_t j = size_t(std::upper_bound(us.begin(), us.end(), uu) - us.begin());
        j = j == 0 ? 0 : j - 1;
        j = std::min(j, n - 2);
        const double seg = us[j + 1] - us[j];
        return lerp(pts[k][j], pts[k][j + 1], seg > 0 ? (uu - us[j]) / seg : 0);
    };
    if (K == 1) {
        ON_3dPoint p = runAt(0, u);
        p.z = z;
        return p;
    }
    size_t k = 0;
    while (k + 2 < K && z > zs[k + 1]) ++k;
    const double dz = zs[k + 1] - zs[k];
    const double t = dz > 0 ? (z - zs[k]) / dz : 0;
    ON_3dPoint p = lerp(runAt(k, u), runAt(k + 1, u), t);
    p.z = z;
    return p;
}

ON_3dVector Facade::out(double u, double z) const
{
    const double h = curved ? std::max(std::min(L * 0.02, us.size() > 1 ? 2 * L / double(us.size()) : L), 1e-9) : std::max(L * 0.5, 1e-9);  // 59C2: local on a long wrapped run
    const ON_3dVector T = at(u + h, z) - at(u - h, z);
    ON_3dVector o(T.y, -T.x, 0);
    if (!o.Unitize()) o = ON_3dVector(d.y, -d.x, 0);
    return o;
}

ON_3dVector Facade::normal(double u, double z) const
{
    const double h = curved ? std::max(std::min(L * 0.02, us.size() > 1 ? 2 * L / double(us.size()) : L), 1e-9) : std::max(L * 0.5, 1e-9);  // 59C2: local on a long wrapped run
    const double hz = std::max((zs.empty() ? 1.0 : zs.back() - zs.front()) * 0.1, 1e-9);
    const ON_3dVector Tu = at(u + h, z) - at(u - h, z), Tz = at(u, z + hz) - at(u, z - hz);
    ON_3dVector N = ON_CrossProduct(Tu, Tz);
    if (!N.Unitize()) return out(u, z);
    if (N * out(u, z) < 0 && std::fabs(N.z) < 0.999) N = -N;
    return N;
}

Band band(const std::vector<const ON_Geometry*>& masses, double z0, double z1, double tol, double m)
{
    return band([&masses, tol](double z) { return form::sections(masses, z, tol); }, z0, z1, tol, m);
}

Band band(const SectionFn& sectionsAt, double z0, double z1, double tol, double m)
{
    Band B;
    const double e = std::max(tol * 10, 1e-4 * m);
    const double za = z0 + e, zb = std::max(z1 - e, za + e);
    B.foot = sectionsAt(za);
    if (B.foot.empty()) return B;
    std::vector<Level> lv{levelOf(B.foot, za), levelOf(sectionsAt(0.5 * (za + zb)), 0.5 * (za + zb)), levelOf(sectionsAt(zb), zb)};
    const Level foot = lv[0];
    const double tolU = 0.01 * m, bendTol = 0.015 * m;
    // Each foot ring at each height: where its vertices are (empty: not found there).
    auto corrAt = [&](size_t ri, const Level& L, std::vector<Pt>& c) {
        const int j = matchRing(foot.rings[ri], foot.hole[ri], L);
        if (j < 0) return false;
        correspond(foot.rings[ri], L.rings[size_t(j)], c);
        return true;
    };
    std::vector<std::vector<std::vector<Pt>>> corr(foot.rings.size());  // ring -> level -> vertex
    std::vector<char> found(foot.rings.size(), 1);
    bool bends = false;
    for (size_t ri = 0; ri < foot.rings.size(); ++ri) {
        corr[ri].resize(3);
        corr[ri][0] = foot.rings[ri];
        for (size_t k = 1; k < 3; ++k)
            if (!corrAt(ri, lv[k], corr[ri][k])) found[ri] = 0;
        if (!found[ri]) continue;
        for (size_t j = 0; j < foot.rings[ri].size() && !bends; ++j)
            if (len(corr[ri][1][j] - lerp2(corr[ri][0][j], corr[ri][2][j], 0.5)) > bendTol) bends = true;
    }
    // Where the surface bends between foot and top: cut at the quarters too.
    if (bends) {
        const double q1 = za + 0.25 * (zb - za), q3 = za + 0.75 * (zb - za);
        Level L1 = levelOf(sectionsAt(q1), q1), L3 = levelOf(sectionsAt(q3), q3);
        lv = {lv[0], L1, lv[1], L3, lv[2]};
        for (size_t ri = 0; ri < foot.rings.size(); ++ri) {
            if (!found[ri]) continue;
            std::vector<Pt> c1, c3;
            if (!corrAt(ri, lv[1], c1) || !corrAt(ri, lv[3], c3)) {
                found[ri] = 0;
                continue;
            }
            corr[ri] = {corr[ri][0], c1, corr[ri][1], c3, corr[ri][2]};
        }
    } else {
        for (auto& c : corr)
            if (c.size() == 3) c = {c[0], c[2]};
        lv = {lv[0], lv[2]};
    }
    std::vector<double> zs;
    for (const Level& L : lv) zs.push_back(L.z);

    for (size_t ri = 0; ri < foot.rings.size(); ++ri) {
        const Ring& R = foot.rings[ri];
        const size_t n = R.size();
        if (n < 3) continue;
        RingBand rb;
        rb.hole = foot.hole[ri];
        rb.matched = found[ri];
        if (!rb.matched) {
            char at[64];
            std::snprintf(at, sizeof at, "%.2f", za);
            B.notes.push_back(std::string("a part of the mass cut at height ") + at + " ends or splits within the storey; its walls there stand upright");
        }
        // The runs: corner to corner (card 59C2: a smooth run, however far it turns, is one facade; a ring with no
        // corner is one facade wrapped all the way round, starting where it looks north so its middle looks south).
        std::vector<size_t> cuts = facadeCorners(R, m);
        if (cuts.empty()) {
            size_t j0 = 0;
            double north = -2;
            for (size_t i = 0; i < n; ++i) {
                const ON_2dVector e = R[(i + 1) % n] - R[i];
                const double l = len(e);
                if (l > 0 && e.x / l > north) north = e.x / l, j0 = i;  // outward (e.y, -e.x) most to +y
            }
            cuts.push_back(j0);
        }
        for (size_t c = 0; c < cuts.size(); ++c) {
            const size_t j0 = cuts[c], j1 = cuts[(c + 1) % cuts.size()];
            std::vector<size_t> idx;
            for (size_t j = j0;; j = (j + 1) % n) {
                idx.push_back(j);
                if (j == j1 && idx.size() > 1) break;
                if (idx.size() > n + 1) break;
            }
            rb.corners.push_back(R[j0]);
            Facade f;
            f.zs = zs;
            // Straight: no turn inside, every point on the chord.
            const Pt A = R[idx.front()], Bp = R[idx.back()];
            const ON_2dVector ch = Bp - A;
            const double chl = len(ch);
            double inner = 0, dev = 0;
            for (size_t q = 1; q + 1 < idx.size(); ++q) {
                inner += std::fabs(turnAt(R, idx[q]));
                if (chl > 0) dev = std::max(dev, std::fabs((R[idx[q]] - A).x * ch.y - (R[idx[q]] - A).y * ch.x) / chl);
            }
            const bool closed = cuts.size() == 1;  // wrapped all the way round: its ends meet
            f.closed = closed;
            f.curved = closed || inner > 3.0 * ON_PI / 180 || dev > tolU;
            f.turn = closed ? std::max(inner, 2 * ON_PI) : inner;
            if (!f.curved) idx = {idx.front(), idx.back()};
            double s = 0;
            f.us.push_back(0);
            for (size_t q = 1; q < idx.size(); ++q) f.us.push_back(s += len(R[idx[q]] - R[idx[q - 1]]));
            f.L = s;
            if (!(f.L > tolU) || !(chl > 0 || closed)) continue;
            f.a = A;
            if (closed) {
                // No chord: the line it is built on runs along its first piece; it looks the way its middle looks.
                const ON_2dVector e0 = R[idx[1]] - R[idx[0]];
                f.d = len(e0) > 0 ? e0 / len(e0) : ON_2dVector(1, 0);
                const Pt mid = pointAt(R, cumOf(R), cumOf(R)[idx[0]] + 0.5 * f.L);
                const Pt mid2 = pointAt(R, cumOf(R), cumOf(R)[idx[0]] + 0.5 * f.L + 1e-3 * f.L);
                const ON_2dVector t = mid2 - mid;
                f.bearing = bearingOf(ON_2dVector(t.y, -t.x));
            } else {
                f.d = ch / chl;
                f.bearing = bearingOf(ON_2dVector(f.d.y, -f.d.x));
            }
            f.pts.resize(zs.size());
            for (size_t k = 0; k < zs.size(); ++k)
                for (size_t q : idx) {
                    const Pt p = rb.matched ? corr[ri][k][q] : R[q];
                    f.pts[k].push_back(ON_3dPoint(p.x, p.y, zs[k]));
                }
            // Upright, a plane wall whose ends move, or a sloped / twisted / curved one.
            bool upright = true, plane = !f.curved;
            const ON_2dVector nrm(f.d.y, -f.d.x);
            for (size_t k = 1; k < zs.size(); ++k)
                for (size_t q = 0; q < idx.size(); ++q) {
                    const Pt p(f.pts[k][q].x, f.pts[k][q].y), p0(f.pts[0][q].x, f.pts[0][q].y);
                    if (len(p - p0) > tolU) upright = false;
                    if (std::fabs((p - A) * nrm) > tolU) plane = false;
                }
            if (upright) {
                f.kind = Facade::Kind::Upright;
                f.slope = ON_PI / 2;
            } else if (plane) {
                f.kind = Facade::Kind::Plane;
                f.slope = ON_PI / 2;
                for (size_t k = 0; k < zs.size(); ++k) {
                    const Pt p0(f.pts[k].front().x, f.pts[k].front().y), p1(f.pts[k].back().x, f.pts[k].back().y);
                    f.extent.push_back({(p0 - A) * f.d, (p1 - A) * f.d});
                }
            } else {
                f.kind = Facade::Kind::Morph;
                const ON_3dVector N = f.normal(0.5 * f.L, 0.5 * (zs.front() + zs.back()));
                f.slope = std::acos(std::clamp(std::fabs(N.z), 0.0, 1.0));
                f.roofLike = std::fabs(N.z) > 0.6;
            }
            rb.facades.push_back(std::move(f));
        }
        B.rings.push_back(std::move(rb));
    }
    return B;
}

namespace {

// The flat pane of an opening: its corners on the surface, the plane through them (outward normal).
struct Pane {
    ON_3dPoint c[4];  // (u0, z0), (u1, z0), (u0, z1), (u1, z1)
    ON_3dPoint mid;
    ON_3dVector n;
    bool ok = false;
};
Pane paneOf(const Facade& F, double u0, double u1, double z0, double z1)
{
    Pane p;
    p.c[0] = F.at(u0, z0), p.c[1] = F.at(u1, z0), p.c[2] = F.at(u0, z1), p.c[3] = F.at(u1, z1);
    p.mid = ON_3dPoint((p.c[0].x + p.c[1].x + p.c[2].x + p.c[3].x) / 4, (p.c[0].y + p.c[1].y + p.c[2].y + p.c[3].y) / 4, (p.c[0].z + p.c[1].z + p.c[2].z + p.c[3].z) / 4);
    p.n = ON_CrossProduct(p.c[3] - p.c[0], p.c[2] - p.c[1]);
    if (!p.n.Unitize()) return p;
    if (p.n * F.out(0.5 * (u0 + u1), 0.5 * (z0 + z1)) < 0) p.n = -p.n;
    p.ok = true;
    return p;
}

}  // namespace

ON_3dPoint MorphMap::operator()(const ON_3dPoint& p) const
{
    const Facade& F = *f;
    const ON_2dVector q(p.x - F.a.x, p.y - F.a.y);
    const double u = q * F.d, w = q * ON_2dVector(F.d.y, -F.d.x), z = p.z;
    for (const Flat& fl : flats) {
        const double e = 1e-6 * std::max(1.0, F.L);
        const double ez = 1e-6 * std::max(1.0, fl.z1 - fl.z0) + 1e-9 * std::max(1.0, std::fabs(z));
        if (u < fl.u0 - e || u > fl.u1 + e || !(fl.u1 > fl.u0) || !(fl.z1 > fl.z0)) continue;
        if (z < fl.z0 - ez || z > fl.z1 + ez) continue;  // card 59C2: panes one above another (a transom) each their own
        const Pane pn = paneOf(F, fl.u0, fl.u1, fl.z0, fl.z1);
        if (!pn.ok) break;
        const double s = (u - fl.u0) / (fl.u1 - fl.u0), t = (z - fl.z0) / (fl.z1 - fl.z0);
        const ON_3dPoint b = lerp(lerp(pn.c[0], pn.c[1], s), lerp(pn.c[2], pn.c[3], s), t);
        const ON_3dPoint onPlane = b - pn.n * ((b - pn.mid) * pn.n);
        return onPlane + pn.n * (w - fl.in);
    }
    const ON_3dVector dir = alongNormal ? F.normal(u, z) : F.out(u, z);
    return F.at(u, z) + dir * w;
}

double flatInset(const Facade& f, double u0, double u1, double z0, double z1)
{
    if (!(u1 > u0) || !(z1 > z0)) return 0;
    const Pane pn = paneOf(f, u0, u1, z0, z1);
    if (!pn.ok) return 0;
    double worst = 0;
    for (int i = 0; i <= 8; ++i)
        for (int j = 0; j <= 4; ++j) worst = std::min(worst, (f.at(u0 + (u1 - u0) * i / 8.0, z0 + (z1 - z0) * j / 4.0) - pn.mid) * pn.n);
    return -worst;
}

std::vector<double> spanBreaks(const Facade& f, double angle, double most)
{
    std::vector<double> out;
    if (!f.curved || f.pts.empty() || f.pts[0].size() < 3 || f.us.size() != f.pts[0].size() || !(angle > 0)) return out;
    const auto& P = f.pts[0];
    double acc = 0, last = 0;
    for (size_t q = 1; q + 1 < P.size(); ++q) {
        const ON_2dVector a(P[q].x - P[q - 1].x, P[q].y - P[q - 1].y), b(P[q + 1].x - P[q].x, P[q + 1].y - P[q].y);
        if (len(a) > 0 && len(b) > 0) acc += std::fabs(std::atan2(a.x * b.y - a.y * b.x, a * b));
        const double u = f.us[q];
        if (acc >= angle || (most > 0 && u - last >= most)) {
            // long straight pieces between: breaks at most `most` apart along them too
            while (most > 0 && u - last > 1.5 * most) out.push_back(last += most);
            out.push_back(u), last = u, acc = 0;
        }
    }
    while (most > 0 && f.L - last > 1.5 * most) out.push_back(last += most);
    return out;
}

double gentlest(const Facade& f)
{
    double best = -1;
    for (size_t k = 0; k + 1 < f.zs.size() && k + 1 < f.pts.size(); ++k) {
        double run = 0;
        for (size_t q = 0; q < f.pts[k].size() && q < f.pts[k + 1].size(); ++q)
            run = std::max(run, std::fabs((f.pts[k + 1][q].x - f.pts[k][q].x) * f.d.y - (f.pts[k + 1][q].y - f.pts[k][q].y) * f.d.x));  // across the facade, not along it
        const double rise = f.zs[k + 1] - f.zs[k];
        if (run > 1e-6 && rise > 0 && (best < 0 || rise / run < best)) best = rise / run;
    }
    return best;
}

namespace {

struct Local {
    double u, w, z;
};
Local localOf(const Facade& F, const ON_3dPoint& p)
{
    const ON_2dVector q(p.x - F.a.x, p.y - F.a.y);
    return {q * F.d, q * ON_2dVector(F.d.y, -F.d.x), p.z};
}

// Knots for one parameter direction running from P0 (t0) to P1 (t1): spans along u where the facade curves (cubic),
// the cut heights along z (where the surface bends).
std::vector<double> breaksFor(const MorphMap& mm, const ON_3dPoint& P0, const ON_3dPoint& P1, double t0, double t1, bool& cubic)
{
    std::vector<double> out;
    cubic = false;
    const Local a = localOf(*mm.f, P0), b = localOf(*mm.f, P1);
    const double du = b.u - a.u, dz = b.z - a.z;
    // Card 59C2: a piece lying within one flat pane stays as it is along u (the pane is a plane).
    bool inFlat = false;
    for (const MorphMap::Flat& fl : mm.flats) {
        const double e = 1e-6 * std::max(1.0, mm.f->L);
        const double ez = 1e-6 * std::max(1.0, fl.z1 - fl.z0) + 1e-9 * std::max(1.0, std::fabs(a.z));
        if (std::min(a.u, b.u) >= fl.u0 - e && std::max(a.u, b.u) <= fl.u1 + e && std::min(a.z, b.z) >= fl.z0 - ez && std::max(a.z, b.z) <= fl.z1 + ez) inFlat = true;
    }
    if (mm.stepU > 0 && !mm.breaksU.empty() && !inFlat && std::fabs(du) > 1e-9) {
        const double lo = std::min(a.u, b.u), hi = std::max(a.u, b.u), e = 1e-6 * std::max(1.0, mm.f->L);
        for (double ub : mm.breaksU)
            if (ub > lo + e && ub < hi - e) out.push_back(t0 + (t1 - t0) * (ub - a.u) / du);
        cubic = !out.empty() || std::fabs(du) > 0.25 * mm.stepU;
    } else if (mm.stepU > 0 && std::fabs(du) > 0.25 * mm.stepU && !inFlat) {
        cubic = true;
        const int spans = std::max(1, int(std::ceil(std::fabs(du) / mm.stepU - 1e-9)));
        for (int i = 1; i < spans; ++i) out.push_back(t0 + (t1 - t0) * double(i) / spans);
    }
    if (std::fabs(dz) > 1e-9)
        for (size_t k = 1; k + 1 < mm.f->zs.size(); ++k) {
            const double s = (mm.f->zs[k] - a.z) / dz;
            if (s > 1e-3 && s < 1 - 1e-3) out.push_back(t0 + (t1 - t0) * s);
        }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end(), [&](double x, double y) { return std::fabs(x - y) < 1e-9 * std::max(1.0, std::fabs(t1 - t0)); }), out.end());
    return out;
}

// Card 59C2: a cubic run of Bezier spans (knots of full multiplicity) through mapped points: each span's inner control
// points set so the span passes through the true points at its thirds (q1, q2), not near them: two pieces sharing a
// line (a face and the edge of a window on it) then agree to well under a millimetre wherever their spans start.
void throughThirds(const ON_3dPoint& P0, const ON_3dPoint& q1, const ON_3dPoint& q2, const ON_3dPoint& P3, ON_3dPoint& P1, ON_3dPoint& P2)
{
    // 12 P1 + 6 P2 = 27 q1 - 8 P0 - P3 ; 6 P1 + 12 P2 = 27 q2 - P0 - 8 P3
    const ON_3dVector a = ON_3dVector(q1) * 27.0 - ON_3dVector(P0) * 8.0 - ON_3dVector(P3);
    const ON_3dVector b = ON_3dVector(q2) * 27.0 - ON_3dVector(P0) - ON_3dVector(P3) * 8.0;
    P1 = ON_3dPoint((a * 2.0 - b) / 18.0);
    P2 = ON_3dPoint((b * 2.0 - a) / 18.0);
}

// Whether a direction of n control points is Bezier spans (3 k + 1 points, every inner knot of multiplicity 3).
bool bezierSpans(const double* knot, int order, int n)
{
    if (order != 4 || n < 4 || (n - 1) % 3 != 0) return false;
    const int kc = order + n - 2;
    for (int i = 3; i + 3 < kc; i += 3)
        if (!(knot[i] == knot[i + 1] && knot[i + 1] == knot[i + 2])) return false;
    return true;
}

void mapCurveCVs(ON_NurbsCurve& c, const MorphMap& mm)
{
    if (!c.IsRational() && bezierSpans(c.Knot(), c.Order(), c.CVCount())) {
        const ON_NurbsCurve pre = c;
        for (int i = 0; i < c.CVCount(); ++i) c.SetCV(i, mm(pre.CV(i) ? ON_3dPoint(pre.CV(i)) : ON_3dPoint::Origin));
        for (int k = 0; k + 3 < c.CVCount(); k += 3) {
            ON_3dPoint P0, P3, P1, P2;
            c.GetCV(k, P0), c.GetCV(k + 3, P3);
            ON_3dPoint a1, a2;
            pre.GetCV(k + 1, a1), pre.GetCV(k + 2, a2);
            throughThirds(P0, mm(a1), mm(a2), P3, P1, P2);
            c.SetCV(k + 1, P1), c.SetCV(k + 2, P2);
        }
        return;
    }
    for (int i = 0; i < c.CVCount(); ++i) {
        ON_4dPoint h;
        c.GetCV(i, h);
        const double w = c.IsRational() && h.w != 0 ? h.w : 1;
        const ON_3dPoint q = mm(ON_3dPoint(h.x / w, h.y / w, h.z / w));
        if (c.IsRational()) c.SetCV(i, ON_4dPoint(q.x * w, q.y * w, q.z * w, w));
        else c.SetCV(i, q);
    }
}

}  // namespace

void morph(ON_Brep& b, const MorphMap& mm)
{
    if (!mm.f) return;
    for (int si = 0; si < b.m_S.Count(); ++si) {
        ON_Surface* s = b.m_S[si];
        if (!s) continue;
        auto* ns = new ON_NurbsSurface();
        if (!s->GetNurbForm(*ns)) {
            delete ns;
            continue;
        }
        for (int dir = 0; dir < 2; ++dir) {
            const ON_Interval d = ns->Domain(dir), o = ns->Domain(1 - dir);
            const ON_3dPoint P0 = dir == 0 ? ns->PointAt(d[0], o.Mid()) : ns->PointAt(o.Mid(), d[0]);
            const ON_3dPoint P1 = dir == 0 ? ns->PointAt(d[1], o.Mid()) : ns->PointAt(o.Mid(), d[1]);
            bool cubic = false;
            const auto br = breaksFor(mm, P0, P1, d[0], d[1], cubic);
            if (cubic && ns->Degree(dir) < 3) ns->IncreaseDegree(dir, 3);
            for (double t : br) ns->InsertKnot(dir, t, cubic ? 3 : 1);
        }
        const ON_NurbsSurface pre = *ns;
        for (int i = 0; i < ns->CVCount(0); ++i)
            for (int j = 0; j < ns->CVCount(1); ++j) {
                ON_4dPoint h;
                ns->GetCV(i, j, h);
                const double w = ns->IsRational() && h.w != 0 ? h.w : 1;
                const ON_3dPoint q = mm(ON_3dPoint(h.x / w, h.y / w, h.z / w));
                if (ns->IsRational()) ns->SetCV(i, j, ON_4dPoint(q.x * w, q.y * w, q.z * w, w));
                else ns->SetCV(i, j, q);
            }
        // Bezier spans along a curved direction: through the true points at each span's thirds.
        if (!ns->IsRational())
            for (int dir = 0; dir < 2; ++dir) {
                if (!bezierSpans(ns->Knot(dir), ns->Order(dir), ns->CVCount(dir))) continue;
                const int other = ns->CVCount(1 - dir);
                for (int j = 0; j < other; ++j)
                    for (int k = 0; k + 3 < ns->CVCount(dir); k += 3) {
                        auto idx = [&](int i) { return dir == 0 ? std::make_pair(i, j) : std::make_pair(j, i); };
                        ON_3dPoint P0, P3, a1, a2, P1, P2;
                        ns->GetCV(idx(k).first, idx(k).second, P0), ns->GetCV(idx(k + 3).first, idx(k + 3).second, P3);
                        pre.GetCV(idx(k + 1).first, idx(k + 1).second, a1), pre.GetCV(idx(k + 2).first, idx(k + 2).second, a2);
                        throughThirds(P0, mm(a1), mm(a2), P3, P1, P2);
                        ns->SetCV(idx(k + 1).first, idx(k + 1).second, P1), ns->SetCV(idx(k + 2).first, idx(k + 2).second, P2);
                    }
            }
        delete s;
        b.m_S[si] = ns;
    }
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        ON_BrepFace& f = b.m_F[fi];
        f.SetProxySurface(b.m_S[f.m_si]);
        f.ClearBoundingBox();
    }
    for (int ci = 0; ci < b.m_C3.Count(); ++ci) {
        ON_Curve* c = b.m_C3[ci];
        if (!c) continue;
        auto* nc = new ON_NurbsCurve();
        if (!c->GetNurbForm(*nc)) {
            delete nc;
            continue;
        }
        const ON_Interval d = nc->Domain();
        bool cubic = false;
        const auto br = breaksFor(mm, nc->PointAt(d[0]), nc->PointAt(d[1]), d[0], d[1], cubic);
        if (cubic && nc->Degree() < 3) nc->IncreaseDegree(3);
        for (double t : br) nc->InsertKnot(t, cubic ? 3 : 1);
        mapCurveCVs(*nc, mm);
        delete c;
        b.m_C3[ci] = nc;
    }
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        ON_BrepEdge& e = b.m_E[ei];
        const ON_Interval pd = e.ProxyCurveDomain();
        e.ChangeEdgeCurve(e.m_c3i);
        if (pd.IsIncreasing() && e.ProxyCurveDomain() != pd) e.SetProxyCurveDomain(pd);
    }
    for (int vi = 0; vi < b.m_V.Count(); ++vi) b.m_V[vi].point = mm(b.m_V[vi].point);
    // Card 59C2: an edge running along a face's parameter lines (every edge of a wall, a frame, a pane hole: they are
    // built on planes along u and up) made the face's own line there, so face and edge agree exactly (moving the edge's
    // points on their own spans left it centimetres off the face where it does not start on a span: such breps were
    // not valid and were dropped). Its ends are the vertices.
    std::vector<int> users(size_t(b.m_C3.Count()), 0);
    for (int ei = 0; ei < b.m_E.Count(); ++ei)
        if (b.m_E[ei].m_c3i >= 0 && b.m_E[ei].m_c3i < b.m_C3.Count()) ++users[size_t(b.m_E[ei].m_c3i)];
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        ON_BrepEdge& e = b.m_E[ei];
        if (e.m_c3i < 0 || e.m_c3i >= b.m_C3.Count() || users[size_t(e.m_c3i)] != 1 || e.m_ti.Count() < 1) continue;
        const ON_BrepTrim& t = b.m_T[e.m_ti[0]];
        const ON_BrepFace* f = t.Face();
        if (!f || f->m_si < 0) continue;
        const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(b.m_S[f->m_si]);
        if (!ns) continue;
        const ON_3dPoint s0 = t.PointAtStart(), s1 = t.PointAtEnd();
        const double du = std::fabs(s1.x - s0.x), dv = std::fabs(s1.y - s0.y);
        const double eu = 1e-9 * std::max(1.0, ns->Domain(0).Length()), ev = 1e-9 * std::max(1.0, ns->Domain(1).Length());
        int dir = -1;
        double c = 0, a0 = 0, a1 = 0;
        if (dv <= ev && du > eu) dir = 0, c = 0.5 * (s0.y + s1.y), a0 = s0.x, a1 = s1.x;
        else if (du <= eu && dv > ev) dir = 1, c = 0.5 * (s0.x + s1.x), a0 = s0.y, a1 = s1.y;
        if (dir < 0) continue;
        ON_Curve* iso = ns->IsoCurve(dir, c);
        if (!iso) continue;
        const bool back = a1 < a0;
        if (!iso->Trim(ON_Interval(std::min(a0, a1), std::max(a0, a1)))) {
            delete iso;
            continue;
        }
        if (back != bool(t.m_bRev3d)) iso->Reverse();
        auto* nc = new ON_NurbsCurve();
        if (!iso->GetNurbForm(*nc)) {
            delete iso, delete nc;
            continue;
        }
        delete iso;
        delete b.m_C3[e.m_c3i];
        b.m_C3[e.m_c3i] = nc;
        e.ChangeEdgeCurve(e.m_c3i);
        e.SetProxyCurveDomain(nc->Domain());
    }
    // The vertices stay where they were put (on the true surface); how far the edges' ends are from them is their
    // tolerance.
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        for (int k = 0; k < 2; ++k) {
            ON_BrepVertex& v = b.m_V[e.m_vi[k]];
            const double d = v.point.DistanceTo(k ? e.PointAtEnd() : e.PointAtStart());
            if (d > 1e-9 && (v.m_tolerance == ON_UNSET_VALUE || v.m_tolerance < 1.5 * d)) v.m_tolerance = 1.5 * d;
        }
    }
    // What is left between an edge and its faces (an edge across a face's spans, a face's own corners): the edge's
    // tolerance, so the brep says how far apart they are.
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        ON_BrepEdge& e = b.m_E[ei];
        const ON_Interval ed = e.Domain();
        double tol = 0;
        for (int k = 0; k < e.m_ti.Count(); ++k) {
            const ON_BrepTrim& t = b.m_T[e.m_ti[k]];
            const ON_BrepFace* f = t.Face();
            if (!f || f->m_si < 0 || !b.m_S[f->m_si]) continue;
            const ON_Interval td = t.Domain();
            for (int q = 0; q <= 8; ++q) {
                const double sN = q / 8.0;
                const ON_3dPoint uv = t.PointAt(td.ParameterAt(sN));
                const ON_3dPoint ps = b.m_S[f->m_si]->PointAt(uv.x, uv.y);
                const ON_3dPoint pe = e.PointAt(ed.ParameterAt(t.m_bRev3d ? 1 - sN : sN));
                tol = std::max(tol, ps.DistanceTo(pe));
            }
        }
        e.m_tolerance = tol > 1e-9 ? 1.5 * tol : 0;
    }
    b.ClearBoundingBox();
    // Card 59D: the surfaces and the edge curves are mapped apart, so across a curved facade (59D's flowing and plated
    // forms) an edge could stand a centimetre or two off its faces' trims and the wall was not valid: where it is, the
    // edges are made again from the faces' trims and the tolerances measured.
    if (!b.IsValid()) {
        const double size = std::max(1e-9, b.BoundingBox().Diagonal().Length());
        RebuildEdgesResult r = rebuildEdges(b, 1e-6 * size);
        if (r.brep && r.brep->IsValid()) b = *r.brep;
    }
}

}  // namespace dn::arch::building::form
