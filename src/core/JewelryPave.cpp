// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Pavé, prongs and bezels (docs/commands/jewelry.md, batch 18, step two). See JewelryPave.h.
#include "core/JewelryPave.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/CountLimit.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

// ---------------------------------------------------------------- a region in the plane

using Loop = std::vector<ON_2dPoint>;

double segmentDistance(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector ab = b - a;
    const double L = ab * ab;
    double t = L > 0 ? ((p - a) * ab) / L : 0;
    t = std::clamp(t, 0.0, 1.0);
    return p.DistanceTo(a + t * ab);
}

struct Region {
    std::vector<Loop> loops;  // even-odd: the outline and its holes
    bool inside(const ON_2dPoint& p) const
    {
        bool in = false;
        for (const Loop& l : loops)
            for (size_t i = 0, j = l.size() - 1; i < l.size(); j = i++)
                if ((l[i].y > p.y) != (l[j].y > p.y) && p.x < (l[j].x - l[i].x) * (p.y - l[i].y) / (l[j].y - l[i].y) + l[i].x) in = !in;
        return in;
    }
    double distance(const ON_2dPoint& p) const
    {
        double d = ON_DBL_MAX;
        for (const Loop& l : loops)
            for (size_t i = 0; i < l.size(); ++i) d = std::min(d, segmentDistance(p, l[i], l[(i + 1) % l.size()]));
        return d;
    }
    // Inside and this far from every edge (negative outside).
    double room(const ON_2dPoint& p) const { return inside(p) ? distance(p) : -distance(p); }
};

struct Disc {
    ON_2dPoint c;   // in the face's (u, v), measured in mm
    double r = 0;
    ON_3dPoint p;   // on the face, in mm
};

}  // namespace

// ---------------------------------------------------------------- Pave

std::vector<PaveGem> paveFace(const ON_BrepFace& face, const ON_Curve* boundary, const PaveSettings& s, double scale, std::string* why)
{
    std::vector<PaveGem> out;
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return out;
    };
    const ON_Surface* srf = face.SurfaceOf();
    const ON_Brep* brep = face.Brep();
    if (!srf || !brep || scale <= 0) return fail("That face cannot be paved.");
    if (s.minSize <= 0 || s.maxSize < s.minSize || s.gap < 0) return fail("Sizes must be above nothing, MaxSize not below MinSize.");
    const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
    // The face's size along u and v (model units per unit of parameter, averaged), so (u, v) can be measured in mm.
    double su = 0, sv = 0;
    int n = 0;
    for (int i = 0; i <= 8; ++i)
        for (int j = 0; j <= 8; ++j) {
            ON_3dPoint p;
            ON_3dVector a, b;
            if (!srf->Ev1Der(du.ParameterAt(i / 8.0), dv.ParameterAt(j / 8.0), p, a, b)) continue;
            su += a.Length(), sv += b.Length(), ++n;
        }
    if (n == 0 || su <= 0 || sv <= 0) return fail("That face cannot be paved.");
    su /= n * scale, sv /= n * scale;  // mm per unit of parameter
    auto toMm = [&](double u, double v) { return ON_2dPoint(u * su, v * sv); };
    // Where a point of the (u, v) in mm lies on the face, in mm: gems are kept apart by straight distances in space.
    auto onFace = [&](const ON_2dPoint& c) { return ON_3dPoint(srf->PointAt(c.x / su, c.y / sv)) / scale; };
    auto disc = [&](const ON_2dPoint& c, double r) { return Disc{c, r, onFace(c)}; };
    Region region;
    if (boundary) {
        Loop l;
        const ON_Interval d = boundary->Domain();
        for (int i = 0; i < 400; ++i) {
            double u = 0, v = 0;
            nearestOnSurface(*srf, boundary->PointAt(d.ParameterAt(i / 400.0)), u, v);
            l.push_back(toMm(u, v));
        }
        region.loops.push_back(l);
    }
    for (int li = 0; li < face.LoopCount(); ++li) {
        const ON_BrepLoop* loop = face.Loop(li);
        if (!loop || (boundary && loop->m_type == ON_BrepLoop::outer)) continue;
        Loop l;
        for (int ti = 0; ti < loop->TrimCount(); ++ti) {
            const ON_BrepTrim* t = loop->Trim(ti);
            const ON_Curve* c = t ? t->TrimCurveOf() : nullptr;
            if (!c) continue;
            const ON_Interval d = c->Domain();
            const int steps = c->Degree() == 1 && c->SpanCount() == 1 ? 1 : 48;
            for (int k = 0; k < steps; ++k) {
                const ON_3dPoint q = c->PointAt(d.ParameterAt(double(k) / steps));
                l.push_back(toMm(q.x, q.y));
            }
        }
        if (l.size() >= 3) region.loops.push_back(l);
    }
    if (region.loops.empty()) return fail("That face has no outline.");
    ON_BoundingBox box;
    for (const Loop& l : region.loops)
        for (const auto& p : l) box.Set(ON_3dPoint(p.x, p.y, 0), box.IsValid());

    const double rMax = 0.5 * s.maxSize, rMin = 0.5 * s.minSize, g = s.gap, m = s.margin;
    // Card 58G: how many of the smallest would fill the outline's box, refused past the limit before any is placed
    // (millimetre gems on a face metres across ran out of memory).
    {
        const double cell = (s.minSize + g) * (s.minSize + g) * std::sqrt(3.0) / 2;
        const double est = (box.m_max.x - box.m_min.x) * (box.m_max.y - box.m_min.y) / std::max(cell, 1e-12);
        if (const std::string w = tooMany(est, "gems"); !w.empty()) {
            if (why) *why = w;
            return out;
        }
    }
    auto rounded = [&](double r) {  // a radius rounded down to the size step
        if (s.step <= 0) return std::min(r, rMax);
        const double size = std::floor(2 * std::min(r, rMax) / s.step + 1e-9) * s.step;
        return 0.5 * size;
    };
    // 1. Hexagonal packing at the largest size; the lattice moved about a little, the fullest kept.
    const double pitch = s.maxSize + g;
    std::vector<Disc> best;
    for (int ox = 0; ox < 4; ++ox)
        for (int oy = 0; oy < 4; ++oy) {
            std::vector<Disc> discs;
            const double x0 = box.m_min.x + pitch * ox / 4.0, y0 = box.m_min.y + pitch * std::sqrt(3.0) / 2 * oy / 4.0;
            const double rowStep = pitch * std::sqrt(3.0) / 2;
            for (int j = 0; y0 + j * rowStep <= box.m_max.y; ++j)
                for (int i = -1; x0 + i * pitch <= box.m_max.x; ++i) {
                    const ON_2dPoint c(x0 + i * pitch + (j % 2 ? pitch / 2 : 0), y0 + j * rowStep);
                    if (region.room(c) >= rMax + m - 1e-9) discs.push_back(disc(c, rMax));
                }
            if (discs.size() > best.size()) best = std::move(discs);
        }
    std::vector<Disc> discs = std::move(best);
    // 2. Relaxed: neighbours closer than the gap pushed apart, gems kept off the edge.
    auto settle = [&](int rounds) {
        for (int it = 0; it < rounds; ++it) {
            bool moved = false;
            for (size_t i = 0; i < discs.size(); ++i) {
                ON_2dVector push(0, 0);
                for (size_t j = 0; j < discs.size(); ++j) {
                    if (i == j) continue;
                    ON_2dVector d = discs[i].c - discs[j].c;
                    const double len = discs[i].p.DistanceTo(discs[j].p), want = discs[i].r + discs[j].r + g + 1e-6, flat = d.Length();
                    if (len >= want - 1e-12 || flat <= 0) continue;
                    push += d * ((want - len) / flat * 0.5 + 1e-9);
                }
                // Off the edge: along the room's slope.
                const double room = region.room(discs[i].c), wantRoom = discs[i].r + m;
                if (room < wantRoom) {
                    const double h = 1e-3;
                    const ON_2dVector grad((region.room(discs[i].c + ON_2dVector(h, 0)) - region.room(discs[i].c - ON_2dVector(h, 0))) / (2 * h),
                                           (region.room(discs[i].c + ON_2dVector(0, h)) - region.room(discs[i].c - ON_2dVector(0, h))) / (2 * h));
                    if (grad.Length() > 0) push += grad * ((wantRoom - room) / grad.Length());
                }
                if (push.Length() > 1e-12) {
                    discs[i].c += push;
                    discs[i].p = onFace(discs[i].c);
                    moved = true;
                }
            }
            if (!moved) break;
        }
    };
    settle(60);
    // Pairs still too close (the edge held them in): the gem in the most of them goes, one at a time.
    for (;;) {
        std::vector<int> clashes(discs.size(), 0);
        int worst = -1;
        for (size_t i = 0; i < discs.size(); ++i)
            for (size_t j = i + 1; j < discs.size(); ++j)
                if (discs[i].p.DistanceTo(discs[j].p) < discs[i].r + discs[j].r + g - 1e-7) ++clashes[i], ++clashes[j];
        for (size_t i = 0; i < discs.size(); ++i)
            if (clashes[i] && (worst < 0 || clashes[i] > clashes[size_t(worst)] ||
                               (clashes[i] == clashes[size_t(worst)] && discs[i].r < discs[size_t(worst)].r)))
                worst = int(i);
        if (worst < 0) break;
        discs.erase(discs.begin() + worst);
    }
    // 3. The room left filled, largest first, down to the smallest size; then each gem grown into the room round it.
    auto allowed = [&](const ON_2dPoint& p, size_t skip) {
        double r = region.room(p) - m;
        const ON_3dPoint q = onFace(p);
        for (size_t j = 0; j < discs.size(); ++j)
            if (j != skip) r = std::min(r, q.DistanceTo(discs[j].p) - discs[j].r - g);
        return r;
    };
    const double cell = std::max(0.02, s.minSize / 5);
    std::vector<ON_2dPoint> candidates;
    std::vector<ON_3dPoint> candidateAt;
    for (double y = box.m_min.y + cell / 2; y < box.m_max.y; y += cell)
        for (double x = box.m_min.x + cell / 2; x < box.m_max.x; x += cell)
            if (region.room(ON_2dPoint(x, y)) >= rMin + m) candidates.emplace_back(x, y), candidateAt.push_back(onFace(ON_2dPoint(x, y)));
    std::vector<double> room(candidates.size());
    for (size_t k = 0; k < candidates.size(); ++k) room[k] = allowed(candidates[k], size_t(-1));
    for (;;) {
        size_t pick = size_t(-1);
        double bestRoom = rMin - 1e-9;
        for (size_t k = 0; k < candidates.size(); ++k)
            if (room[k] > bestRoom) bestRoom = room[k], pick = k;
        if (pick == size_t(-1)) break;
        const Disc d = disc(candidates[pick], rounded(bestRoom));
        if (d.r < rMin - 1e-9) {
            room[pick] = -1;
            continue;
        }
        discs.push_back(d);
        for (size_t k = 0; k < candidates.size(); ++k) room[k] = std::min(room[k], candidateAt[k].DistanceTo(d.p) - d.r - g);
    }
    for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i < discs.size(); ++i) discs[i].r = std::max(discs[i].r, rounded(std::min(rMax, allowed(discs[i].c, i))));
    // 4. Onto the face; in 3D, any pair still closer than the gap loses its smaller gem.
    std::vector<PaveGem> gems;
    for (const Disc& d : discs) {
        const double u = d.c.x / su, v = d.c.y / sv;
        ON_3dPoint p;
        ON_3dVector a, b;
        if (!srf->Ev1Der(u, v, p, a, b)) continue;
        ON_3dVector nrm = ON_CrossProduct(a, b);
        if (!nrm.Unitize()) continue;
        if (face.m_bRev) nrm = -nrm;
        if (brep->IsSolid() && brep->SolidOrientation() < 0) nrm = -nrm;
        if (s.flip) nrm = -nrm;
        gems.push_back({p, nrm, 2 * d.r});
    }
    std::vector<bool> keep(gems.size(), true);
    for (size_t i = 0; i < gems.size(); ++i)
        for (size_t j = i + 1; j < gems.size(); ++j)
            if (keep[i] && keep[j] &&
                gems[i].at.DistanceTo(gems[j].at) < (0.5 * (gems[i].size + gems[j].size) + g - 1e-7) * scale)
                keep[gems[i].size < gems[j].size ? i : j] = false;
    for (size_t i = 0; i < gems.size(); ++i)
        if (keep[i]) out.push_back(gems[i]);
    if (out.empty() && why) *why = "Not even one gem of MinSize fits on that face.";
    return out;
}

// ---------------------------------------------------------------- Prongs

const char* prongShapeName(ProngShape s)
{
    switch (s) {
    case ProngShape::Round: return "Round";
    case ProngShape::Claw: return "Claw";
    case ProngShape::V: return "V";
    }
    return "Round";
}

std::optional<ProngShape> prongShapeNamed(const std::string& text)
{
    const std::string t = lower(text);
    for (ProngShape s : {ProngShape::Round, ProngShape::Claw, ProngShape::V})
        if (!t.empty() && lower(prongShapeName(s)).rfind(t, 0) == 0) return s;
    return std::nullopt;
}

namespace {

// How far the outline reaches from its middle in direction `a` (radians, in the frame's x, y).
double reach(const std::vector<ON_2dPoint>& o, double a)
{
    const ON_2dVector d(std::cos(a), std::sin(a));
    double best = 0;
    for (size_t i = 0; i < o.size(); ++i) {
        const ON_2dPoint& p = o[i];
        const ON_2dPoint& q = o[(i + 1) % o.size()];
        const ON_2dVector e = q - p;
        const double den = d.x * e.y - d.y * e.x;
        if (std::abs(den) < 1e-15) continue;
        const double t = (p.x * e.y - p.y * e.x) / den;          // along the ray
        const double s = (p.x * d.y - p.y * d.x) / den;          // along the edge
        if (t > 0 && s >= -1e-12 && s <= 1 + 1e-12) best = std::max(best, t);
    }
    return best;
}

double prongHeight(const GemSpec& g, const ProngSettings& s) { return s.height > 0 ? s.height : 0.6 * g.crown * g.width; }

// The directions (radians in the gem's frame) of a gem's own prongs.
std::vector<double> prongAngles(const GemSpec& g, const ProngSettings& s)
{
    std::vector<double> a;
    const int n = std::max(1, s.count);
    const double turn = s.angle * ON_PI / 180;
    const bool rect = g.cut == GemCut::Princess || g.cut == GemCut::Baguette || g.cut == GemCut::Asscher || g.cut == GemCut::Emerald ||
                      g.cut == GemCut::Radiant;
    if (rect && n == 4) {  // at the corners
        const double c = std::atan2(g.length, g.width);
        for (double v : {c, ON_PI - c, ON_PI + c, 2 * ON_PI - c}) a.push_back(v + turn);
        return a;
    }
    if (g.cut == GemCut::Trillion && n == 3) {  // at the corners: up, and down left and right
        const double c = std::atan2(g.length, g.width);
        for (double v : {ON_PI / 2, ON_PI + c, -c}) a.push_back(v + turn);
        return a;
    }
    if ((g.cut == GemCut::Pear || g.cut == GemCut::Marquise || g.cut == GemCut::Heart) && n >= 1) {
        // One at the point (marquise: both points), the rest evenly round.
        const double first = g.cut == GemCut::Heart ? -ON_PI / 2 : ON_PI / 2;
        for (int i = 0; i < n; ++i) a.push_back(first + 2 * ON_PI * i / n + turn);
        return a;
    }
    for (int i = 0; i < n; ++i) a.push_back(ON_PI / n + 2 * ON_PI * i / n + turn);
    return a;
}

// A gem's own prongs.
std::vector<Prong> ownProngs(const GemInfo& gi, int index, const ProngSettings& s)
{
    std::vector<Prong> out;
    const GemSpec& g = gi.spec;
    const double k = gi.scale, D = s.diameter;
    const auto outline = gemOutline(g);
    const double zb = gemCuletBottom(g) - s.below, zt = gemGirdleTop(g) + prongHeight(g, s);
    for (double a : prongAngles(g, s)) {
        const double r = reach(outline, a);
        // Round prongs stand a quarter of their width over the girdle; a V hugs the corner, its notch just inside it.
        const double at = s.shape == ProngShape::V ? r : r + 0.25 * D;
        const ON_3dVector radial = std::cos(a) * gi.frame.xaxis + std::sin(a) * gi.frame.yaxis;
        Prong p;
        p.axis = gi.frame.zaxis;
        p.base = gi.frame.origin + radial * (at * k) + p.axis * (zb * k);
        p.length = (zt - zb) * k;
        p.outward = radial;
        p.gems = {index};
        out.push_back(p);
    }
    return out;
}

// The point as far from three circles' edges as from each other (where a shared prong sits between three gems).
ON_3dPoint betweenThree(const ON_3dPoint c[3], const double r[3])
{
    ON_3dPoint p = (c[0] + c[1] + c[2]) / 3;
    for (int it = 0; it < 200; ++it) {
        double e[3], mean = 0;
        for (int m = 0; m < 3; ++m) mean += (e[m] = p.DistanceTo(c[m]) - r[m]) / 3;
        ON_3dVector step(0, 0, 0);
        for (int m = 0; m < 3; ++m) {
            ON_3dVector d = p - c[m];
            if (!d.Unitize()) continue;
            step -= (e[m] - mean) * d * 0.5;
        }
        p += step;
        if (step.Length() < 1e-12) break;
    }
    return p;
}

}  // namespace

std::vector<Prong> prongLayout(const std::vector<GemInfo>& gems, const ProngSettings& s)
{
    std::vector<Prong> out;
    if (!s.shared || gems.size() < 2) {
        for (size_t i = 0; i < gems.size(); ++i)
            for (auto& p : ownProngs(gems[i], int(i), s)) out.push_back(std::move(p));
        return out;
    }
    // Pavé: neighbours (girdles closer than a prong and a half) share the prongs in the gaps between three of them.
    const size_t n = gems.size();
    std::vector<double> rad(n);
    for (size_t i = 0; i < n; ++i) rad[i] = 0.5 * std::max(gems[i].spec.width, gems[i].spec.length) * gems[i].scale;
    auto gapOf = [&](size_t i, size_t j) { return gems[i].frame.origin.DistanceTo(gems[j].frame.origin) - rad[i] - rad[j]; };
    const double k0 = gems[0].scale;
    const double near = 1.5 * s.diameter * k0;
    std::vector<std::vector<bool>> nb(n, std::vector<bool>(n, false));
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) nb[i][j] = nb[j][i] = gapOf(i, j) < near;
    auto addAt = [&](const ON_3dPoint& mid, const std::vector<int>& idx) {
        // Standing along the gems' mean axis, from their mean culet up to above their mean girdle.
        ON_3dVector axis(0, 0, 0);
        double zb = 0, zt = 0;
        for (int i : idx) {
            axis += gems[size_t(i)].frame.zaxis;
            zb += gemCuletBottom(gems[size_t(i)].spec) - s.below;
            zt += gemGirdleTop(gems[size_t(i)].spec) + prongHeight(gems[size_t(i)].spec, s);
        }
        axis.Unitize();
        zb /= double(idx.size()), zt /= double(idx.size());
        // `mid` lies in the girdles' middle; the base that far down.
        ON_3dPoint m(0, 0, 0);
        for (int i : idx) m += gems[size_t(i)].frame.origin;
        m /= double(idx.size());
        ON_3dPoint onPlane = mid - ((mid - m) * axis) * axis;
        Prong p;
        p.axis = axis;
        p.base = onPlane + axis * (zb * k0);
        p.length = (zt - zb) * k0;
        ON_3dVector out0 = onPlane - m;
        out0 = out0 - (out0 * axis) * axis;
        if (!out0.Unitize()) out0.PerpendicularTo(axis), out0.Unitize();
        p.outward = out0;
        p.gems = idx;
        out.push_back(p);
    };
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) {
            if (!nb[i][j]) continue;
            for (size_t l = j + 1; l < n; ++l) {
                if (!nb[i][l] || !nb[j][l]) continue;
                const ON_3dPoint c[3] = {gems[i].frame.origin, gems[j].frame.origin, gems[l].frame.origin};
                const double r[3] = {rad[i], rad[j], rad[l]};
                const ON_3dPoint p = betweenThree(c, r);
                // Only where the prong sits in the gap between them (not off past one side).
                bool fits = true;
                for (int m = 0; m < 3; ++m)
                    if (p.DistanceTo(c[m]) - r[m] > near) fits = false;
                if (fits) addAt(p, {int(i), int(j), int(l)});
            }
        }
    // Gems at the edge of the field: their own prongs where no shared one is near and no other gem is in the way.
    for (size_t i = 0; i < n; ++i)
        for (const Prong& own : ownProngs(gems[i], int(i), s)) {
            const ON_3dPoint at = own.base - own.axis * ((own.base - gems[i].frame.origin) * own.axis);
            bool clear = true;
            for (const Prong& p : out) {
                const ON_3dPoint q = p.base - p.axis * ((p.base - gems[i].frame.origin) * p.axis);
                if (q.DistanceTo(at) < 1.5 * s.diameter * k0) clear = false;
            }
            for (size_t j = 0; j < n && clear; ++j)
                if (j != i && at.DistanceTo(gems[j].frame.origin) < rad[j] + 0.25 * s.diameter * k0) clear = false;
            if (clear) out.push_back(own);
        }
    return out;
}

std::unique_ptr<ON_Brep> prongSolid(const Prong& p, const ProngSettings& s, double scale)
{
    const double r = 0.5 * s.diameter * scale, L = p.length;
    if (r <= 0 || L <= r) return nullptr;
    ON_3dVector x = p.outward - (p.outward * p.axis) * p.axis;
    if (!x.Unitize()) x.PerpendicularTo(p.axis), x.Unitize();
    if (s.shape == ProngShape::V) {
        // A V seen from above, its point outward, its notch hugging the stone's corner. Card 66E-2: each arm as thick
        // as the prong's diameter (it was 0.42 of it, under what casting takes); the notch and the arms' inner ends,
        // where the stone sits, stay where they were.
        const double D = s.diameter, t = D, k = t / std::sqrt(2.0);
        std::vector<ON_2dPoint> v{ON_2dPoint(-0.1 * D + 2 * k, 0), ON_2dPoint(-0.5 * D + k, 0.4 * D + k),   ON_2dPoint(-0.5 * D, 0.4 * D),
                                  ON_2dPoint(-0.1 * D, 0),         ON_2dPoint(-0.5 * D, -0.4 * D),         ON_2dPoint(-0.5 * D + k, -0.4 * D - k)};
        const ON_Plane f(p.base, x, ON_CrossProduct(p.axis, x));
        // A prism: the V at the bottom and at the top.
        std::vector<ON_3dPoint> pts;
        for (double z : {0.0, L})
            for (const auto& q : v) pts.push_back(f.PointAt(q.x * scale, q.y * scale) + p.axis * z);
        const int m = int(v.size());
        std::vector<std::vector<int>> faces;
        std::vector<int> bottom, top;
        for (int i = m - 1; i >= 0; --i) bottom.push_back(i);
        for (int i = 0; i < m; ++i) top.push_back(m + i);
        faces.push_back(bottom);
        faces.push_back(top);
        for (int i = 0; i < m; ++i) faces.push_back({i, (i + 1) % m, m + (i + 1) % m, m + i});
        return polyhedronBrep(pts, faces, 1e-7 * (1 + p.base.DistanceTo(ON_3dPoint::Origin)));
    }
    // Round and claw: a profile turned round the axis; a claw narrows to 60% at its top.
    const double rt = s.shape == ProngShape::Claw ? 0.6 * r : r;
    const ON_Plane pl(p.base, x, p.axis);
    auto P = [&](double a, double b) { return pl.PointAt(a, b); };
    ON_PolyCurve profile;
    profile.Append(new ON_LineCurve(P(0, 0), P(r, 0)));
    profile.Append(new ON_LineCurve(P(r, 0), P(rt, L - rt)));
    ON_Arc tip(ON_Plane(P(0, L - rt), x, p.axis), rt, ON_PI / 2);
    profile.Append(new ON_ArcCurve(tip));
    std::string why;
    auto b = revolveCurve(profile, ON_Line(p.base, p.base + p.axis), 2 * ON_PI, 1e-7 * (1 + scale), why);
    if (!b || !b->IsSolid()) return nullptr;
    if (b->SolidOrientation() < 0) b->Flip();
    return b;
}

// ---------------------------------------------------------------- Bezel

double bezelTop(const GemSpec& g, const BezelSettings&) { return gemGirdleTop(g) + 0.35 * g.crown * g.width; }
double bezelBottom(const GemSpec& g, const BezelSettings& s)
{
    return s.height > 0 ? bezelTop(g, s) - s.height : -gemGirdleTop(g) - 0.5 * g.pavilion * g.width;
}

std::unique_ptr<ON_Brep> bezelSolid(const GemInfo& gem, const BezelSettings& s)
{
    const GemSpec& g = gem.spec;
    if (s.thickness <= 0 || s.lip < 0) return nullptr;
    const auto o = gemOutline(g);
    const size_t n = o.size();
    // Each corner's outward miter (a side moved out by 1 moves the corner by this).
    std::vector<ON_2dVector> mit(n);
    for (size_t i = 0; i < n; ++i) {
        ON_2dVector e1 = o[i] - o[(i + n - 1) % n], e2 = o[(i + 1) % n] - o[i];
        e1.Unitize(), e2.Unitize();
        const ON_2dVector n1(e1.y, -e1.x), n2(e2.y, -e2.x);
        const double kk = 1 + n1 * n2;
        mit[i] = kk > 1e-6 ? (n1 + n2) / kk : n1;
    }
    const double zt = bezelTop(g, s), zb = bezelBottom(g, s), gt = gemGirdleTop(g);
    if (zb >= gt) return nullptr;
    // The wall's section (out from the girdle, up): inside up to the girdle's top, then leaning in over the stone.
    const std::vector<std::pair<double, double>> prof{{0, zb}, {s.thickness, zb}, {s.thickness, zt}, {-s.lip, zt}, {0, gt}};
    const double k = gem.scale;
    std::vector<ON_3dPoint> pts;
    for (const auto& [d, z] : prof)
        for (size_t i = 0; i < n; ++i) {
            const ON_2dPoint q = o[i] + d * mit[i];
            pts.push_back(gem.frame.PointAt(q.x * k, q.y * k) + gem.frame.zaxis * (z * k));
        }
    const int m = int(prof.size()), N = int(n);
    std::vector<std::vector<int>> faces;
    for (int a = 0; a < m; ++a)
        for (int i = 0; i < N; ++i) {
            const int b = (a + 1) % m, j = (i + 1) % N;
            faces.push_back({a * N + i, b * N + i, b * N + j, a * N + j});
        }
    // Faces out: the signed volume says which way they turned.
    double vol = 0;
    for (const auto& f : faces)
        for (size_t i = 1; i + 1 < f.size(); ++i)
            vol += ON_3dVector(pts[size_t(f[0])]) * ON_CrossProduct(ON_3dVector(pts[size_t(f[i])]), ON_3dVector(pts[size_t(f[i + 1])]));
    if (vol < 0)
        for (auto& f : faces) std::reverse(f.begin(), f.end());
    return polyhedronBrep(pts, faces, 1e-7 * (1 + gem.frame.origin.DistanceTo(ON_3dPoint::Origin)) + 1e-9 * k);
}

}  // namespace dn
