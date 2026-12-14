// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SurfaceRebuild.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "core/CurveStructure.h"
#include "core/KnotEdit.h"
#include "core/Rebuild.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// The faces of `b`, each as a surface of its own (a single surface: itself).
std::vector<std::unique_ptr<ON_Brep>> facesOf(const ON_Brep& b)
{
    if (b.m_F.Count() == 1) {
        std::vector<std::unique_ptr<ON_Brep>> one;
        one.push_back(std::make_unique<ON_Brep>(b));
        return one;
    }
    return explodeBrep(b);
}

// The pieces joined into as few as they will go; the joined ones first, then those left on their own.
std::vector<std::unique_ptr<ON_Brep>> joinAllPieces(std::vector<std::unique_ptr<ON_Brep>> pieces, double tol)
{
    if (pieces.size() < 2) return pieces;
    std::vector<const ON_Brep*> ptrs;
    for (const auto& p : pieces) ptrs.push_back(p.get());
    JoinBrepsResult j = joinBreps(ptrs, tol);
    std::vector<bool> used(pieces.size(), false);
    for (const auto& u : j.used)
        for (int i : u) used[size_t(i)] = true;
    std::vector<std::unique_ptr<ON_Brep>> out = std::move(j.breps);
    for (size_t i = 0; i < pieces.size(); ++i)
        if (!used[i]) out.push_back(std::move(pieces[i]));
    return out;
}

}  // namespace

std::string PointCount::text() const
{
    if (!relative) return std::to_string(value);
    return (value >= 0 ? "+" : "") + std::to_string(value);
}

bool parsePointCount(const std::string& sIn, PointCount& out)
{
    std::string s;
    for (char c : sIn)
        if (c != ' ') s.push_back(c);
    if (s.empty()) return false;
    const bool rel = s[0] == '+' || s[0] == '-';
    const std::string digits = rel ? s.substr(1) : s;
    if (digits.empty() || digits.size() > 6) return false;
    for (char c : digits)
        if (c < '0' || c > '9') return false;
    const int v = std::atoi(digits.c_str());
    out.relative = rel;
    out.value = s[0] == '-' ? -v : v;
    return rel || v > 0;
}

int freePoints(const ON_NurbsSurface& n, int dir) { return n.IsPeriodic(dir) ? n.CVCount(dir) - n.Degree(dir) : n.CVCount(dir); }

SurfaceChange changeEachFace(const ON_Brep& b, const FaceChange& change, double tol)
{
    SurfaceChange r;
    std::vector<std::unique_ptr<ON_Brep>> made;
    for (auto& face : facesOf(b)) {
        double dev = 0;
        std::string why;
        auto out = change(*face, dev, why);
        if (!out) {
            r.why = why.empty() ? "The surface could not be changed." : why;
            return r;
        }
        r.deviation = std::max(r.deviation, dev);
        if (made.empty()) {
            ON_NurbsSurface n;
            if (surfaceForm(*out, n)) r.uPoints = freePoints(n, 0), r.vPoints = freePoints(n, 1);
        }
        made.push_back(std::move(out));
    }
    // The faces moved apart by up to the deviation each: joined within that.
    r.breps = made.size() == 1 ? std::move(made) : joinAllPieces(std::move(made), std::max(tol, 2.5 * r.deviation));
    return r;
}

std::unique_ptr<ON_Brep> rebuildFaceUV(const ON_Brep& face, int dir, const PointCount& count, double tol, double& deviation,
                                       std::string& why)
{
    ON_NurbsSurface n;
    if (!surfaceForm(face, n)) {
        why = "Only surfaces and polysurfaces can be rebuilt.";
        return nullptr;
    }
    const ON_NurbsSurface before = n;
    for (int d = 0; d < 2; ++d) {
        if (dir != 2 && d != dir) continue;
        const int points = count.forNow(freePoints(n, d));
        auto s = rebuildSurfaceDirection(n, d, points, why);
        if (!s) return nullptr;
        n = *s;
    }
    auto out = brepWithForm(face, n, tol);
    if (!out || !out->IsValid()) {
        why = "The trimmed edges could not be kept on the rebuilt surface.";
        return nullptr;
    }
    deviation = shapeDeviation(n, before);
    return out;
}

std::unique_ptr<ON_Brep> makeUniformFaceUV(const ON_Brep& face, int dir, double tol, double& deviation, std::string& why)
{
    StructureResult r = makeUniform(face, tol, dir);
    if (!r.geometry) {
        why = r.why;
        return nullptr;
    }
    deviation = r.deviation;
    std::unique_ptr<ON_Brep> out(ON_Brep::Cast(r.geometry.release()));
    return out;
}

SurfaceChange convertToSingleSpans(const ON_Brep& b, double tol)
{
    SurfaceChange r;
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    for (auto& faceIn : facesOf(b)) {
        // The face on its surface's NURBS form, so every piece is one span of a spline.
        ON_NurbsSurface n;
        if (!surfaceForm(*faceIn, n)) {
            r.why = "Only surfaces and polysurfaces can be converted.";
            return r;
        }
        auto face = brepWithForm(*faceIn, n, tol);
        if (!face) {
            r.why = "The trimmed edges could not be kept on the surface.";
            return r;
        }
        std::vector<IsoLine> lines;
        for (int dir = 0; dir < 2; ++dir)
            for (double k : interiorKnots(n, dir)) lines.push_back({dir, k});
        if (lines.empty()) {
            pieces.push_back(std::move(face));
            continue;
        }
        IsoSplit split = splitAtIsoLines(*face, 0, lines, tol);
        if (split.pieces.empty()) {
            pieces.push_back(std::move(face));  // the trims leave it all in one span
            continue;
        }
        for (auto& p : split.pieces) pieces.push_back(std::move(p));
    }
    r.uPoints = r.vPoints = 0;
    r.breps = joinAllPieces(std::move(pieces), tol);
    return r;
}

namespace {

// The middles of the spans of `breaks` whose error is above `limit` (wide enough to be cut again); added to `breaks`.
bool splitSpans(std::vector<double>& breaks, const std::vector<double>& spanErr, double limit, double minWidth)
{
    std::vector<double> add;
    for (size_t k = 0; k + 1 < breaks.size(); ++k)
        if (spanErr[k] > limit && breaks[k + 1] - breaks[k] > 2 * minWidth) add.push_back(0.5 * (breaks[k] + breaks[k + 1]));
    if (add.empty()) return false;
    breaks.insert(breaks.end(), add.begin(), add.end());
    std::sort(breaks.begin(), breaks.end());
    return true;
}

// How far `want` is from the curve: from the point at `t`, slid to the nearest by Newton (never more than at `t`).
double offCurve(const ON_Curve& c, const ON_3dPoint& want, double t, double atLeast)
{
    double best = c.PointAt(t).DistanceTo(want);
    if (best <= atLeast) return best;
    const ON_Interval d = c.Domain();
    for (int it = 0; it < 12; ++it) {
        ON_3dPoint q;
        ON_3dVector d1, d2;
        if (!c.Ev2Der(t, q, d1, d2)) break;
        const ON_3dVector r = q - want;
        const double f = r * d1, df = d1 * d1 + r * d2;
        if (!(std::abs(df) > 1e-300)) break;
        t = std::clamp(t - f / df, d.Min(), d.Max());
        best = std::min(best, c.PointAt(t).DistanceTo(want));
    }
    return best;
}

// The same on a surface from (u, v).
double offSurface(const ON_Surface& s, const ON_3dPoint& want, double u, double v, double atLeast)
{
    const double atParam = s.PointAt(u, v).DistanceTo(want);
    if (atParam <= atLeast) return atParam;
    return std::min(atParam, nearestOnSurfaceSeeded(s, want, u, v));
}

size_t spanOf(const std::vector<double>& breaks, double t)
{
    const auto it = std::upper_bound(breaks.begin() + 1, breaks.end() - 1, t);
    return size_t(it - breaks.begin()) - 1;
}

}  // namespace

std::unique_ptr<ON_NurbsSurface> fitSurfaceWithin(const ON_Surface& s, double fitTol, int uDegree, int vDegree,
                                                  double& deviation, std::string& why)
{
    deviation = 0;
    if (!(fitTol > 0)) {
        why = "The tolerance must be more than 0.";
        return nullptr;
    }
    for (int d : {uDegree, vDegree})
        if (d < 1 || d > 11) {
            why = "The degree must be between 1 and 11.";
            return nullptr;
        }
    const int deg[2] = {uDegree, vDegree};
    const ON_Interval dom[2] = {s.Domain(0), s.Domain(1)};
    // Samples: several per span of the original (its NURBS form), more for a finer one.
    int cvs[2] = {8, 8};
    ON_NurbsSurface form;
    if (s.GetNurbForm(form)) cvs[0] = form.CVCount(0), cvs[1] = form.CVCount(1);
    std::vector<double> ts[2], mids[2];
    for (int d = 0; d < 2; ++d) {
        const int K = std::clamp(6 * cvs[d], 40, 200);
        for (int k = 0; k < K; ++k) ts[d].push_back(dom[d].ParameterAt(double(k) / (K - 1)));
        for (int k = 0; k + 1 < K; ++k) mids[d].push_back(0.5 * (ts[d][size_t(k)] + ts[d][size_t(k + 1)]));
    }
    const size_t Ku = ts[0].size(), Kv = ts[1].size();
    std::vector<std::vector<ON_3dPoint>> Q(Ku, std::vector<ON_3dPoint>(Kv)), M(Ku - 1, std::vector<ON_3dPoint>(Kv - 1));
    for (size_t i = 0; i < Ku; ++i)
        for (size_t j = 0; j < Kv; ++j) Q[i][j] = s.PointAt(ts[0][i], ts[1][j]);
    for (size_t i = 0; i + 1 < Ku; ++i)
        for (size_t j = 0; j + 1 < Kv; ++j) M[i][j] = s.PointAt(mids[0][i], mids[1][j]);
    const double minWidth[2] = {2.5 * dom[0].Length() / double(Ku - 1), 2.5 * dom[1].Length() / double(Kv - 1)};

    std::vector<double> breaks[2] = {{dom[0].Min(), dom[0].Max()}, {dom[1].Min(), dom[1].Max()}};
    std::unique_ptr<ON_NurbsSurface> fit;
    double worst = 0;
    for (int round = 0; round < 400; ++round) {
        fit = fitSurfaceToGridWithBreaks(ts[0], ts[1], Q, breaks[0], breaks[1], uDegree, vDegree, true);
        if (!fit) {
            why = "The surface could not be fitted.";
            return nullptr;
        }
        // How far off it is, at the samples and between them; per span in each direction.
        worst = 0;
        std::vector<double> spanErr[2] = {std::vector<double>(breaks[0].size() - 1, 0.0), std::vector<double>(breaks[1].size() - 1, 0.0)};
        // Distances to the nearest point (a flat surface is fitted exactly however its parameters run); a point
        // already within half the tolerance at the same parameters is not looked at further.
        auto note = [&](double u, double v, const ON_3dPoint& want) {
            const double e = offSurface(*fit, want, u, v, 0.5 * fitTol);
            worst = std::max(worst, e);
            double& a = spanErr[0][spanOf(breaks[0], u)];
            double& b = spanErr[1][spanOf(breaks[1], v)];
            a = std::max(a, e), b = std::max(b, e);
        };
        for (size_t i = 0; i < Ku; ++i)
            for (size_t j = 0; j < Kv; ++j) note(ts[0][i], ts[1][j], Q[i][j]);
        for (size_t i = 0; i + 1 < Ku; ++i)
            for (size_t j = 0; j + 1 < Kv; ++j) note(mids[0][i], mids[1][j], M[i][j]);
        if (worst <= fitTol) break;
        // Which direction needs the points: rows of samples along each direction, each fitted as a curve with that
        // direction's knots alone; a span is cut where those curves are off by more than half the tolerance.
        bool added = false;
        for (int d = 0; d < 2; ++d) {
            const auto& along = ts[d];
            const auto& across = ts[1 - d];
            std::vector<double> rowErr(breaks[d].size() - 1, 0.0);
            const size_t stride = std::max<size_t>(1, across.size() / 24);
            for (size_t j = 0; j < across.size(); j += stride) {
                std::vector<ON_3dPoint> pts;
                for (size_t i = 0; i < along.size(); ++i) pts.push_back(d == 0 ? Q[i][j] : Q[j][i]);
                auto c = fitCurveToSamplesWithBreaks(along, pts, breaks[d], deg[d]);
                if (!c) continue;
                for (size_t i = 0; i < along.size(); ++i) {
                    double& e = rowErr[spanOf(breaks[d], along[i])];
                    e = std::max(e, offCurve(*c, pts[i], along[i], 0.25 * fitTol));
                }
                for (size_t i = 0; i + 1 < along.size(); ++i) {
                    const double t = 0.5 * (along[i] + along[i + 1]);
                    const ON_3dPoint want = d == 0 ? s.PointAt(t, across[j]) : s.PointAt(across[j], t);
                    double& e = rowErr[spanOf(breaks[d], t)];
                    e = std::max(e, offCurve(*c, want, t, 0.25 * fitTol));
                }
            }
            added = splitSpans(breaks[d], rowErr, 0.5 * fitTol, minWidth[d]) || added;
        }
        // Each direction alone is close enough but not both together: cut where the whole fit is off.
        if (!added)
            for (int d = 0; d < 2; ++d) added = splitSpans(breaks[d], spanErr[d], fitTol, minWidth[d]) || added;
        if (!added) break;  // the spans cannot be cut finer for these samples
    }
    if (worst > fitTol) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "The surface could not be fitted within %g (closest %g).", fitTol, worst);
        why = buf;
        return nullptr;
    }
    // The deviation: each sample of the original (and the points between) to its nearest point on the fit.
    for (size_t i = 0; i < Ku; ++i)
        for (size_t j = 0; j < Kv; ++j) deviation = std::max(deviation, offSurface(*fit, Q[i][j], ts[0][i], ts[1][j], 0));
    for (size_t i = 0; i + 1 < Ku; ++i)
        for (size_t j = 0; j + 1 < Kv; ++j) deviation = std::max(deviation, offSurface(*fit, M[i][j], mids[0][i], mids[1][j], 0));
    return fit;
}

std::unique_ptr<ON_Brep> fitFace(const ON_Brep& face, double fitTol, int uDegree, int vDegree, double tol, double& deviation,
                                 std::string& why)
{
    if (face.m_F.Count() != 1 || !face.m_F[0].SurfaceOf()) {
        why = "Only surfaces and polysurfaces can be fitted.";
        return nullptr;
    }
    auto fit = fitSurfaceWithin(*face.m_F[0].SurfaceOf(), fitTol, uDegree, vDegree, deviation, why);
    if (!fit) return nullptr;
    auto out = brepWithForm(face, *fit, tol);
    if (!out || !out->IsValid()) {
        why = "The trimmed edges could not be kept on the fitted surface.";
        return nullptr;
    }
    return out;
}

}  // namespace dn
