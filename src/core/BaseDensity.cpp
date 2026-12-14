// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE4 (docs/commands/section_cage.md, "CAGE4"): moderate loop density as numbers. See BaseDensity.h.

#include "core/BaseDensity.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/SubDNet.h"

namespace dn {

namespace {

std::string num(double v, const char* f = "%.3g")
{
    char b[48];
    std::snprintf(b, sizeof b, f, std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}
std::string pct(double share) { return num(100 * share, "%.0f") + " %"; }
const char* axisName(int a) { return a == 0 ? "x" : a == 1 ? "y" : "z"; }

double percentile(std::vector<double> v, double q)
{
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, size_t(std::floor(q * double(v.size() - 1) + 0.5)))];
}

double angleDeg(const ON_3dVector& a, const ON_3dVector& b)
{
    return std::acos(std::clamp(a * b, -1.0, 1.0)) * 180.0 / ON_PI;
}

}  // namespace

BaseDensityReport analyzeBaseDensity(const SubDNet& net, const BaseDensityLimits& lim)
{
    BaseDensityReport r;
    const int nf = int(net.faces.size());
    if (nf == 0) return r.why = "the cage has no faces", r;
    r.faces = nf;
    ON_BoundingBox box;
    for (const auto& p : net.pts) box.Set(p, box.IsValid());
    const ON_3dVector ext = box.Diagonal();
    const double diag = std::max(ext.Length(), 1e-9);
    r.lengthAxis = lim.lengthAxis >= 0 && lim.lengthAxis <= 2 ? lim.lengthAxis : (ext.x >= ext.y && ext.x >= ext.z ? 0 : ext.y >= ext.z ? 1 : 2);
    r.upAxis = r.lengthAxis == 2 ? 1 : 2;
    const int A = r.lengthAxis, U = r.upAxis;

    std::vector<ON_3dVector> normal(static_cast<size_t>(nf));
    std::vector<double> area(static_cast<size_t>(nf), 0), size(static_cast<size_t>(nf), 0);
    std::vector<ON_3dPoint> centre(static_cast<size_t>(nf));
    for (int f = 0; f < nf; ++f) {
        const auto& F = net.faces[size_t(f)];
        ON_3dVector n(0, 0, 0);
        for (size_t i = 0; i < F.size(); ++i) {
            const ON_3dPoint a = net.pts[size_t(F[i])], b = net.pts[size_t(F[(i + 1) % F.size()])];
            n.x += (a.y - b.y) * (a.z + b.z);
            n.y += (a.z - b.z) * (a.x + b.x);
            n.z += (a.x - b.x) * (a.y + b.y);
        }
        area[size_t(f)] = 0.5 * n.Length();
        n.Unitize();
        normal[size_t(f)] = n;
        size[size_t(f)] = std::sqrt(area[size_t(f)]);
        centre[size_t(f)] = net.center(f);
        r.area += area[size_t(f)];
    }
    // The face across each edge.
    std::map<std::pair<int, int>, std::vector<int>> edgeFaces;
    for (int f = 0; f < nf; ++f) {
        const auto& F = net.faces[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i) edgeFaces[SubDNet::key(F[i], F[(i + 1) % F.size()])].push_back(f);
    }
    auto across = [&](int f, int a, int b) -> int {  // -1: open, creased or not one other face
        const auto key = SubDNet::key(a, b);
        if (net.creases.count(key)) return -1;
        const auto it = edgeFaces.find(key);
        if (it == edgeFaces.end() || it->second.size() != 2) return -1;
        return it->second[0] == f ? it->second[1] : it->second[0];
    };
    r.faceAngle.assign(size_t(nf), 0);
    r.faceClass.assign(size_t(nf), 0);
    std::vector<ON_3dVector> turnDir(static_cast<size_t>(nf), ON_3dVector::ZeroVector);  // the direction the face turns most along
    std::vector<double> aspect(static_cast<size_t>(nf), 1);
    for (int f = 0; f < nf; ++f) {
        const auto& F = net.faces[size_t(f)];
        const size_t k = F.size();
        auto mid = [&](size_t i) { return 0.5 * (net.pts[size_t(F[i])] + net.pts[size_t(F[(i + 1) % k])]); };
        auto turn = [&](size_t i) -> double {  // -1 unknown
            const int g = across(f, F[i], F[(i + 1) % k]);
            return g < 0 ? -1 : angleDeg(normal[size_t(f)], normal[size_t(g)]);
        };
        if (k == 4) {
            double tA = 0, tB = 0;
            int cA = 0, cB = 0;
            for (size_t i : {size_t(0), size_t(2)})
                if (const double t = turn(i); t >= 0) tA += t, ++cA;
            for (size_t i : {size_t(1), size_t(3)})
                if (const double t = turn(i); t >= 0) tB += t, ++cB;
            tA = cA ? tA / cA : 0, tB = cB ? tB / cB : 0;
            const ON_3dVector dA = mid(2) - mid(0), dB = mid(3) - mid(1);
            const double wA = dA.Length(), wB = dB.Length();
            aspect[size_t(f)] = std::max(wA, wB) > 1e-12 ? std::min(wA, wB) / std::max(wA, wB) : 1;
            r.faceAngle[size_t(f)] = std::max(tA, tB);
            turnDir[size_t(f)] = tA >= tB ? dA : dB;
            // A narrow face that turns steeply across its narrow way: one of a support pair beside a tight turn.
            const double narrowTurn = wA <= wB ? tA : tB;
            if (aspect[size_t(f)] < 0.45 && narrowTurn > lim.goodHi) r.faceClass[size_t(f)] = 3;
        } else {
            double best = 0;
            for (size_t i = 0; i < k; ++i)
                if (const double t = turn(i); t > best) best = t, turnDir[size_t(f)] = mid(i) - centre[size_t(f)];
            r.faceAngle[size_t(f)] = best;
        }
        if (r.faceClass[size_t(f)] == 3) continue;
        const double a = r.faceAngle[size_t(f)];
        if (a > lim.coarseDeg) r.faceClass[size_t(f)] = 1;
        else if (a < lim.denseDeg && size[size_t(f)] < lim.tinyShare * diag) r.faceClass[size_t(f)] = 2;
    }
    // Regions: the length in five, each in a lower and an upper half.
    const int bands = 5;
    auto regionOf = [&](const ON_3dPoint& p) {
        const double t = ext[A] > 1e-12 ? (p[A] - box.m_min[A]) / ext[A] : 0;
        const int b = std::clamp(int(t * bands), 0, bands - 1);
        const int h = p[U] >= 0.5 * (box.m_min[U] + box.m_max[U]) ? 1 : 0;
        return b * 2 + h;
    };
    r.regions.resize(size_t(bands * 2));
    for (int b = 0; b < bands; ++b)
        for (int h = 0; h < 2; ++h)
            r.regions[size_t(b * 2 + h)].name = std::string("along ") + axisName(A) + " " + std::to_string(b * 100 / bands) + "-" + std::to_string((b + 1) * 100 / bands) +
                                               " %, " + (h ? "upper" : "lower");
    struct Worst {
        double angle = -1;
        int face = -1;
    };
    std::vector<Worst> worstCoarse(r.regions.size()), worstDense(r.regions.size());
    std::vector<double> angles;
    double bending = 0, inBand = 0;
    for (int f = 0; f < nf; ++f) {
        const int g = regionOf(centre[size_t(f)]);
        auto& R = r.regions[size_t(g)];
        const double a = area[size_t(f)];
        const int c = r.faceClass[size_t(f)];
        R.faces++, R.area += a;
        (c == 1 ? R.coarse : c == 2 ? R.dense : c == 3 ? R.support : R.good) += a;
        (c == 1 ? r.coarseShare : c == 2 ? r.denseShare : c == 3 ? r.supportShare : r.goodShare) += a;
        if (c == 3) continue;
        const double ang = r.faceAngle[size_t(f)];
        angles.push_back(ang);
        if (ang >= lim.denseDeg) {
            bending += a;
            if (ang >= lim.goodLo && ang <= lim.goodHi) inBand += a;
        }
        if (ang > R.worstAngle) R.worstAngle = ang, R.worstAt = centre[size_t(f)];
        if (c == 1 && ang > worstCoarse[size_t(g)].angle) worstCoarse[size_t(g)] = {ang, f};
        if (c == 2 && (worstDense[size_t(g)].face < 0 || size[size_t(f)] < size[size_t(worstDense[size_t(g)].face)])) worstDense[size_t(g)] = {ang, f};
    }
    if (r.area > 0) r.coarseShare /= r.area, r.denseShare /= r.area, r.supportShare /= r.area, r.goodShare /= r.area;
    r.medianAngle = percentile(angles, 0.5);
    r.p90Angle = percentile(angles, 0.9);
    r.inBandShare = bending > 0 ? inBand / bending : 1;
    // Size grading across smooth edges (support pairs and narrow faces graded into a turn left out).
    std::vector<std::pair<double, ON_3dPoint>> steps;
    for (const auto& [e, fs] : edgeFaces) {
        if (fs.size() != 2 || net.creases.count(e)) continue;
        const int a = fs[0], b = fs[1];
        if (r.faceClass[size_t(a)] == 3 || r.faceClass[size_t(b)] == 3 || aspect[size_t(a)] < 0.45 || aspect[size_t(b)] < 0.45) continue;
        ++r.gradingChecked;
        const double lo = std::max(std::min(size[size_t(a)], size[size_t(b)]), 1e-12);
        const double q = std::max(size[size_t(a)], size[size_t(b)]) / lo;
        const ON_3dPoint at = 0.5 * (net.pts[size_t(e.first)] + net.pts[size_t(e.second)]);
        if (q > r.gradingWorst) r.gradingWorst = q, r.gradingWorstAt = at;
        if (q > lim.grading) {
            ++r.gradingSteps;
            ++r.regions[size_t(regionOf(at))].gradingSteps;
        }
    }
    // Each region's verdict and advice.
    auto where = [&](int f) {
        const ON_3dPoint& c = centre[size_t(f)];
        const ON_3dVector d = turnDir[size_t(f)];
        const double along = d.Length() > 1e-12 ? std::abs(d[A]) / d.Length() : 0;
        const int C = 3 - A - U;
        if (along > 0.7)  // the surface turns along the length: a loop across it
            return std::make_pair(std::string("across the length near ") + axisName(A) + " = " + num(c[A], "%.0f") + " (SectionCage: a station there)", true);
        return std::make_pair(std::string("along the length near ") + axisName(U) + " = " + num(c[U], "%.0f") + ", " + axisName(C) + " = " + num(std::abs(c[C]), "%.0f") +
                                  " (SectionCage: a point in each section there)",
                              false);
    };
    std::vector<std::pair<double, std::string>> adv;
    for (size_t g = 0; g < r.regions.size(); ++g) {
        auto& R = r.regions[g];
        if (R.area <= 0) continue;
        R.coarse /= R.area, R.dense /= R.area, R.good /= R.area, R.support /= R.area;
        R.verdict = R.coarse > lim.regionShare ? "too coarse" : R.dense > lim.regionShare ? "too dense" : "good";
        if (R.verdict == "too coarse" && worstCoarse[g].face >= 0) {
            R.advice = "add a loop " + where(worstCoarse[g].face).first + ": its spans turn up to " + num(worstCoarse[g].angle, "%.0f") + " deg (aim " +
                       num(lim.goodLo, "%.0f") + "-" + num(lim.goodHi, "%.0f") + ")";
            adv.push_back({R.coarse * R.area, R.name + ": " + R.advice});
        } else if (R.verdict == "too dense" && worstDense[g].face >= 0) {
            R.advice = "remove a loop " + where(worstDense[g].face).first + ": its small faces turn under " + num(lim.denseDeg, "%.0f") + " deg";
            adv.push_back({R.dense * R.area, R.name + ": " + R.advice});
        }
        if (R.gradingSteps) {
            std::string s = std::to_string(R.gradingSteps) + " edge(s) where the face size steps by more than " + num(lim.grading) + "x: grade the loops in over a few rows";
            R.advice += (R.advice.empty() ? "" : "; ") + s;
        }
    }
    std::sort(adv.begin(), adv.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& a : adv) r.advice.push_back(a.second);
    if (r.gradingSteps && r.gradingWorstAt.IsValid())
        r.advice.push_back("the largest size step " + num(r.gradingWorst) + "x near (" + num(r.gradingWorstAt.x, "%.0f") + ", " + num(r.gradingWorstAt.y, "%.0f") + ", " +
                           num(r.gradingWorstAt.z, "%.0f") + "): grade the loops in over a few rows");
    r.ok = true;
    return r;
}

BaseDensityReport analyzeBaseDensity(const ON_SubD& s, const BaseDensityLimits& lim) { return analyzeBaseDensity(subdNet(s), lim); }

std::string baseDensitySummary(const BaseDensityReport& r, const BaseDensityLimits& lim)
{
    if (!r.ok) return r.why;
    int coarse = 0, dense = 0, good = 0;
    for (const auto& g : r.regions)
        if (g.area > 0) (g.verdict == "too coarse" ? coarse : g.verdict == "too dense" ? dense : good)++;
    std::string s = "density good on " + pct(r.goodShare + r.supportShare) + " of the area (" + pct(r.goodShare) + " good spans, " + pct(r.supportShare) +
                    " support pairs at tight turns; too coarse " + pct(r.coarseShare) + ", too dense " + pct(r.denseShare) + "); the surface turns " +
                    num(r.medianAngle, "%.0f") + " deg a span at the median, " + num(r.p90Angle, "%.0f") + " at the 90th percentile (a bend holds at " +
                    num(lim.goodLo, "%.0f") + "-" + num(lim.goodHi, "%.0f") + ", over " + num(lim.coarseDeg, "%.0f") + " is too coarse; " + pct(r.inBandShare) +
                    " of the bending area is in that band); " + std::to_string(r.gradingSteps) + " of " + std::to_string(r.gradingChecked) +
                    " smooth edges step in face size by more than " + num(lim.grading) + "x; regions: " + std::to_string(good) + " good, " + std::to_string(coarse) +
                    " too coarse, " + std::to_string(dense) + " too dense";
    if (!r.advice.empty()) s += ". First: " + r.advice.front();
    return s;
}

}  // namespace dn
