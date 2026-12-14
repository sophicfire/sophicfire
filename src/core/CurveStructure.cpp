// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveStructure.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/CurveMath.h"
#include "core/KnotEdit.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// One direction of a NURBS curve or surface: its order and knots, and its control points as rows (a curve's row is one
// control point; a surface's row is every control point with the same index in this direction), each row's numbers as
// stored (homogeneous when rational).
struct Strip {
    int order = 0;
    int dim = 3;
    bool rational = false;
    std::vector<double> knots;
    std::vector<std::vector<double>> rows;
    int count() const { return int(rows.size()); }
    int degree() const { return order - 1; }
};

int cvSize(const Strip& s) { return s.rational ? s.dim + 1 : s.dim; }

Strip stripOf(const ON_NurbsCurve& c)
{
    Strip s;
    s.order = c.Order();
    s.dim = c.Dimension();
    s.rational = c.IsRational();
    s.knots.assign(c.m_knot, c.m_knot + c.KnotCount());
    for (int i = 0; i < c.CVCount(); ++i) s.rows.emplace_back(c.CV(i), c.CV(i) + c.CVSize());
    return s;
}

Strip stripOf(const ON_NurbsSurface& n, int dir)
{
    Strip s;
    s.order = n.Order(dir);
    s.dim = n.Dimension();
    s.rational = n.IsRational();
    s.knots.assign(n.Knot(dir), n.Knot(dir) + n.KnotCount(dir));
    const int other = n.CVCount(1 - dir), size = n.CVSize();
    for (int i = 0; i < n.CVCount(dir); ++i) {
        std::vector<double> row;
        row.reserve(size_t(other * size));
        for (int j = 0; j < other; ++j) {
            const double* cv = dir == 0 ? n.CV(i, j) : n.CV(j, i);
            row.insert(row.end(), cv, cv + size);
        }
        s.rows.push_back(std::move(row));
    }
    return s;
}

ON_NurbsCurve curveOf(const Strip& s)
{
    ON_NurbsCurve c(s.dim, s.rational, s.order, s.count());
    for (int i = 0; i < c.KnotCount(); ++i) c.m_knot[i] = s.knots[size_t(i)];
    for (int i = 0; i < s.count(); ++i) std::copy(s.rows[size_t(i)].begin(), s.rows[size_t(i)].end(), c.CV(i));
    return c;
}

ON_NurbsSurface surfaceOf(const ON_NurbsSurface& n, int dir, const Strip& s)
{
    const int other = 1 - dir;
    ON_NurbsSurface out(n.Dimension(), n.IsRational(), dir == 0 ? s.order : n.Order(0), dir == 1 ? s.order : n.Order(1),
                        dir == 0 ? s.count() : n.CVCount(0), dir == 1 ? s.count() : n.CVCount(1));
    for (int i = 0; i < out.KnotCount(dir); ++i) out.m_knot[dir][i] = s.knots[size_t(i)];
    for (int i = 0; i < out.KnotCount(other); ++i) out.m_knot[other][i] = n.Knot(other)[i];
    const int size = n.CVSize();
    for (int i = 0; i < s.count(); ++i)
        for (int j = 0; j < n.CVCount(other); ++j) {
            const double* from = s.rows[size_t(i)].data() + size_t(j * size);
            std::copy(from, from + size, dir == 0 ? out.CV(i, j) : out.CV(j, i));
        }
    return out;
}

// Whether two rows are at the same places (their points, not their homogeneous numbers).
bool sameRows(const Strip& s, const std::vector<double>& a, const std::vector<double>& b, double tol)
{
    const int size = cvSize(s);
    for (size_t k = 0; k + size_t(size) <= a.size(); k += size_t(size)) {
        const double wa = s.rational ? a[k + size_t(s.dim)] : 1, wb = s.rational ? b[k + size_t(s.dim)] : 1;
        double d2 = 0;
        for (int c = 0; c < s.dim; ++c) {
            const double d = a[k + size_t(c)] / wa - b[k + size_t(c)] / wb;
            d2 += d * d;
        }
        if (std::sqrt(d2) > tol) return false;
    }
    return true;
}

double rangeStart(const Strip& s) { return s.knots[size_t(s.degree() - 1)]; }
double rangeEnd(const Strip& s) { return s.knots[size_t(s.count() - 1)]; }

bool clampedAt(const Strip& s, int end)
{
    return ON_IsKnotVectorClamped(s.order, s.count(), s.knots.data(), end);
}

// Even knots over the same range; clamped ends stay clamped, unclamped ones continue the even spacing.
void makeEven(Strip& s)
{
    const int d = s.degree(), n = s.count();
    const double t0 = rangeStart(s), t1 = rangeEnd(s), step = (t1 - t0) / (n - d);
    const bool clamp0 = clampedAt(s, 0), clamp1 = clampedAt(s, 1);
    for (int i = 0; i < int(s.knots.size()); ++i) {
        double k = t0 + (i - (d - 1)) * step;
        if (i < d - 1 && clamp0) k = t0;
        if (i > n - 1 && clamp1) k = t1;
        if (i == n - 1) k = t1;  // exactly
        s.knots[size_t(i)] = k;
    }
}

// The strip's rows weighted at t: sum of N_i(t) row_i over its basis (knots as they are, `wrap` > 0: row i + wrap is row
// i, for a periodic one written by its distinct rows).
void addBasis(int order, int count, const std::vector<double>& knots, double t, std::vector<std::pair<int, double>>& out)
{
    const int span = ON_NurbsSpanIndex(order, count, knots.data(), t, 0, 0);
    std::vector<double> N(size_t(order * order), 0.0);
    ON_EvaluateNurbsBasis(order, knots.data() + span, t, N.data());
    for (int i = 0; i < order; ++i) out.push_back({span + i, N[size_t(i)]});
}

// Solves the m x m system a x = b (b: one right side per row of numbers, `width` numbers each) by Gaussian elimination
// with partial pivoting. False when singular.
bool solve(std::vector<double> a, std::vector<std::vector<double>>& b, int m)
{
    for (int col = 0; col < m; ++col) {
        int piv = col;
        for (int r = col + 1; r < m; ++r)
            if (std::fabs(a[size_t(r * m + col)]) > std::fabs(a[size_t(piv * m + col)])) piv = r;
        if (std::fabs(a[size_t(piv * m + col)]) < 1e-14) return false;
        if (piv != col) {
            for (int k = 0; k < m; ++k) std::swap(a[size_t(col * m + k)], a[size_t(piv * m + k)]);
            std::swap(b[size_t(col)], b[size_t(piv)]);
        }
        for (int r = 0; r < m; ++r) {
            if (r == col) continue;
            const double f = a[size_t(r * m + col)] / a[size_t(col * m + col)];
            if (f == 0) continue;
            for (int k = col; k < m; ++k) a[size_t(r * m + k)] -= f * a[size_t(col * m + k)];
            for (std::size_t k = 0; k < b[size_t(r)].size(); ++k) b[size_t(r)][k] -= f * b[size_t(col)][k];
        }
    }
    for (int r = 0; r < m; ++r)
        for (double& x : b[size_t(r)]) x /= a[size_t(r * m + r)];
    return true;
}

// The clamped closed strip written in periodic form with the same shape, if it has one: knots the same inside the range
// with a single knot at the seam (a periodic spline has no repeated knot there), the rows fitted to the strip (in the
// numbers as stored, so weights too). It has one only when the strip is smooth enough across its seam; `miss` is how far
// the fitted rows' numbers end up from the strip's (0 up to rounding when it has one).
bool periodicExact(Strip& s, double& miss)
{
    const int d = s.degree(), n = s.count(), order = s.order;
    const double t0 = rangeStart(s), t1 = rangeEnd(s), T = t1 - t0;
    // Knots inside the range: t0, the clamped strip's inner knots, t1.
    std::vector<double> inside = {t0};
    for (int i = d; i <= n - 2; ++i) inside.push_back(s.knots[size_t(i)]);
    inside.push_back(t1);
    const int L = int(inside.size()) - 1;  // spans (with repeats) in the range
    const int m = L, M = m + d;            // distinct rows, rows written
    if (M < order + 2 || m < d + 1) return false;
    std::vector<double> knots(size_t(M + d - 1));
    for (int j = 0; j <= L; ++j) knots[size_t(d - 1 + j)] = inside[size_t(j)];
    for (int i = d - 2; i >= 0; --i) knots[size_t(i)] = knots[size_t(i + L)] - T;
    for (int i = d - 1 + L + 1; i < M + d - 1; ++i) knots[size_t(i)] = knots[size_t(i - L)] + T;
    // Samples: d + 2 in every span of the range.
    // Samples away from the seam (more than d spans) count far more, so what cannot be kept changes near the seam only.
    std::vector<double> ts, weights;
    for (int j = 0; j < L; ++j) {
        const double a = inside[size_t(j)], b = inside[size_t(j + 1)];
        if (!(b > a)) continue;
        const double w = std::min(j, L - 1 - j) < d ? 1.0 : 1e4;
        for (int k = 0; k <= d + 1; ++k) {
            ts.push_back(a + (b - a) * (k + 0.5) / (d + 2));
            weights.push_back(w);
        }
    }
    const std::size_t width = s.rows[0].size();
    std::vector<double> ata(size_t(m * m), 0.0);
    std::vector<std::vector<double>> atb(size_t(m), std::vector<double>(width, 0.0));
    std::vector<std::vector<double>> targets;
    std::vector<std::vector<std::pair<int, double>>> rowsAt;
    for (std::size_t q = 0; q < ts.size(); ++q) {
        const double t = ts[q], weight = weights[q];
        std::vector<std::pair<int, double>> old, now;
        addBasis(order, n, s.knots, t, old);
        addBasis(order, M, knots, t, now);
        std::vector<double> target(width, 0.0);
        for (auto [i, w] : old)
            for (std::size_t k = 0; k < width; ++k) target[k] += w * s.rows[size_t(i)][k];
        for (auto& [i, w] : now) i %= m;
        for (auto [i, wi] : now) {
            for (auto [j, wj] : now) ata[size_t(i * m + j)] += weight * wi * wj;
            for (std::size_t k = 0; k < width; ++k) atb[size_t(i)][k] += weight * wi * target[k];
        }
        targets.push_back(std::move(target));
        rowsAt.push_back(std::move(now));
    }
    if (!solve(ata, atb, m)) return false;
    miss = 0;
    for (std::size_t q = 0; q < ts.size(); ++q) {
        std::vector<double> got(width, 0.0);
        for (auto [i, w] : rowsAt[q])
            for (std::size_t k = 0; k < width; ++k) got[k] += w * atb[size_t(i)][k];
        for (std::size_t k = 0; k < width; ++k) miss = std::max(miss, std::fabs(got[k] - targets[q][k]));
    }
    s.rows = atb;
    for (int i = 0; i < d; ++i) s.rows.push_back(atb[size_t(i)]);
    s.knots = std::move(knots);
    return true;
}

// The clamped closed strip's distinct rows (the closing one, and any repeated next to each other, once) wrapped round
// with even periodic knots over the same range: smooth everywhere. False when too few rows are left.
bool periodicSmooth(Strip& s, double tol)
{
    const int d = s.degree();
    std::vector<std::vector<double>> distinct;
    for (int i = 0; i < s.count() - 1; ++i)  // the last row is the first again (closed)
        if (distinct.empty() || !sameRows(s, distinct.back(), s.rows[size_t(i)], tol)) distinct.push_back(s.rows[size_t(i)]);
    while (distinct.size() > 1 && sameRows(s, distinct.back(), distinct.front(), tol)) distinct.pop_back();
    const int m = int(distinct.size());
    if (m < d + 1) return false;
    const double t0 = rangeStart(s), t1 = rangeEnd(s), step = (t1 - t0) / m;
    s.rows = distinct;
    for (int i = 0; i < d; ++i) s.rows.push_back(distinct[size_t(i)]);
    const int n = s.count();
    s.knots.assign(size_t(n + d - 1), 0);
    for (int i = 0; i < n + d - 1; ++i) s.knots[size_t(i)] = t0 + (i - (d - 1)) * step;
    s.knots[size_t(n - 1)] = t1;
    return true;
}

bool closedStrip(const Strip& s, double tol) { return s.count() > 2 && sameRows(s, s.rows.front(), s.rows.back(), tol); }

const char* const kCornerAtSeam =
    "The seam is not smooth (a corner, or a kink in its parameters): a periodic shape is smooth there, so with Smooth=No "
    "it cannot stay the same. Use Smooth=Yes.";

// How far fitted numbers may miss and still count as the same shape: rounding, for the object's size.
double exactness(const ON_BoundingBox& box) { return 1e-10 * (1 + box.Diagonal().Length()); }

const char* const kOnlyCurvesSurfaces = "Only curves and single surfaces can be changed.";

// The NURBS form of a curve, or of a single surface (with the brep it came from); false for anything else.
bool formsOf(const ON_Geometry& g, std::unique_ptr<ON_NurbsCurve>& curve, ON_NurbsSurface& surface, const ON_Brep*& brep)
{
    brep = nullptr;
    if (const auto* c = ON_Curve::Cast(&g)) {
        curve = curveForm(*c);
        return curve != nullptr;
    }
    if (const auto* b = ON_Brep::Cast(&g)) {
        if (b->m_F.Count() != 1 || !surfaceForm(*b, surface)) return false;
        brep = b;
        return true;
    }
    return false;
}

// The changed surface put back into the brep (trims kept on the same parameters).
bool finishSurface(StructureResult& r, const ON_Brep& b, const ON_NurbsSurface& before, const ON_NurbsSurface& after,
                   bool exact, double tol)
{
    if (!after.IsValid()) {
        r.why = "The surface could not be changed.";
        return false;
    }
    auto made = brepWithForm(b, after, tol);
    if (!made || !made->IsValid()) {
        r.why = "The trimmed edges could not be kept on the changed surface.";
        return false;
    }
    r.deviation = exact ? 0 : shapeDeviation(before, after);
    r.geometry = std::move(made);
    return true;
}

bool finishCurve(StructureResult& r, const ON_NurbsCurve& before, ON_NurbsCurve after, bool exact)
{
    if (!after.IsValid()) {
        r.why = "The curve could not be changed.";
        return false;
    }
    r.deviation = exact ? 0 : shapeDeviation(before, after);
    r.geometry = std::make_unique<ON_NurbsCurve>(std::move(after));
    return true;
}

}  // namespace

double shapeDeviation(const ON_Curve& a, const ON_Curve& b)
{
    const ON_Interval dom = b.Domain();
    const int samples = 400;
    double worst = 0;
    for (int i = 0; i <= samples; ++i) {
        const ON_3dPoint p = b.PointAt(dom.ParameterAt(double(i) / samples));
        worst = std::max(worst, p.DistanceTo(a.PointAt(closestParameter(a, p))));
    }
    return worst;
}

double shapeDeviation(const ON_Surface& a, const ON_Surface& b)
{
    const ON_Interval du = b.Domain(0), dv = b.Domain(1);
    const int samples = 16;
    double worst = 0;
    for (int i = 0; i <= samples; ++i)
        for (int j = 0; j <= samples; ++j) {
            const ON_3dPoint p = b.PointAt(du.ParameterAt(double(i) / samples), dv.ParameterAt(double(j) / samples));
            double u = 0, v = 0;
            nearestOnSurface(a, p, u, v);
            worst = std::max(worst, p.DistanceTo(a.PointAt(u, v)));
        }
    return worst;
}

StructureResult makeUniform(const ON_Geometry& g, double tol, int dir)
{
    StructureResult r;
    std::unique_ptr<ON_NurbsCurve> c;
    ON_NurbsSurface n;
    const ON_Brep* b = nullptr;
    if (!formsOf(g, c, n, b)) {
        r.why = kOnlyCurvesSurfaces;
        return r;
    }
    if (c) {
        Strip s = stripOf(*c);
        makeEven(s);
        finishCurve(r, *c, curveOf(s), false);
        return r;
    }
    ON_NurbsSurface out = n;
    for (int d = 0; d < 2; ++d) {
        if (dir != 2 && d != dir) continue;
        Strip s = stripOf(out, d);
        makeEven(s);
        out = surfaceOf(out, d, s);
    }
    finishSurface(r, *b, n, out, false, tol);
    return r;
}

StructureResult makePeriodic(const ON_Geometry& g, int dir, bool smooth, double tol)
{
    StructureResult r;
    std::unique_ptr<ON_NurbsCurve> c;
    ON_NurbsSurface n;
    const ON_Brep* b = nullptr;
    if (!formsOf(g, c, n, b)) {
        r.why = kOnlyCurvesSurfaces;
        return r;
    }
    if (c) {
        if (c->IsPeriodic()) {
            r.why = "The curve is periodic already.";
            return r;
        }
        if (!c->IsClosed()) {
            r.why = "Only closed curves can be made periodic.";
            return r;
        }
        if (c->Degree() < 2) {
            r.why = "A degree 1 curve cannot be periodic: it has corners at every control point.";
            return r;
        }
        ON_NurbsCurve clamped(*c);
        clamped.ClampEnd(2);
        Strip s = stripOf(clamped);
        if (!closedStrip(s, tol)) {
            r.why = "Only closed curves can be made periodic.";
            return r;
        }
        if (smooth) {
            // Two ways, the one that moves the shape less: the control points kept with even knots, or the knots kept
            // inside the range (a circle's doubled ones too) with the seam knot single and the points fitted.
            Strip even = s, fitted = s;
            double miss = 0;
            const bool okEven = periodicSmooth(even, tol), okFit = periodicExact(fitted, miss);
            ON_NurbsCurve a = okEven ? curveOf(even) : ON_NurbsCurve(), b = okFit ? curveOf(fitted) : ON_NurbsCurve();
            const bool useEven = okEven && a.IsPeriodic(), useFit = okFit && b.IsPeriodic() && b.IsValid();
            if (!useEven && !useFit) {
                r.why = "The curve has too few control points to be made periodic.";
                return r;
            }
            if (useEven && (!useFit || shapeDeviation(*c, a) <= shapeDeviation(*c, b))) s = even;
            else s = fitted;
        } else {
            double miss = 0;
            if (!periodicExact(s, miss) || miss > exactness(clamped.BoundingBox())) {
                r.why = kCornerAtSeam;
                return r;
            }
        }
        ON_NurbsCurve out = curveOf(s);
        if (!out.IsPeriodic()) {
            r.why = "The curve could not be made periodic.";
            return r;
        }
        finishCurve(r, *c, std::move(out), !smooth);
        return r;
    }
    ON_NurbsSurface out = n;
    int changed = 0;
    std::string why;
    for (int d = 0; d < 2; ++d) {
        if (dir != 2 && dir != d) continue;
        const char* name = d == 0 ? "U" : "V";
        if (out.IsPeriodic(d)) {
            why = std::string("The surface is periodic in ") + name + " already.";
            continue;
        }
        if (!out.IsClosed(d)) {
            why = std::string("The surface is not closed in ") + name + ": only a closed direction can be made periodic.";
            continue;
        }
        if (out.Degree(d) < 2) {
            why = std::string("The surface is degree 1 in ") + name + ": it cannot be periodic.";
            continue;
        }
        ON_NurbsSurface clamped(out);
        clamped.ClampEnd(d, 2);
        Strip s = stripOf(clamped, d);
        if (!closedStrip(s, tol)) {
            why = std::string("The surface is not closed in ") + name + ": only a closed direction can be made periodic.";
            continue;
        }
        if (smooth) {
            // As for curves: the one of the two ways that moves the shape less.
            Strip even = s, fitted = s;
            double miss = 0;
            const bool okEven = periodicSmooth(even, tol), okFit = periodicExact(fitted, miss);
            ON_NurbsSurface a, b;
            if (okEven) a = surfaceOf(clamped, d, even);
            if (okFit) b = surfaceOf(clamped, d, fitted);
            const bool useEven = okEven && a.IsPeriodic(d), useFit = okFit && b.IsPeriodic(d) && b.IsValid();
            if (!useEven && !useFit) {
                why = std::string("The surface has too few control points in ") + name + " to be made periodic.";
                continue;
            }
            const bool pickEven = useEven && (!useFit || shapeDeviation(clamped, a) <= shapeDeviation(clamped, b));
            out = pickEven ? a : b;
            ++changed;
            continue;
        }
        double miss = 0;
        if ((!periodicExact(s, miss) || miss > exactness(clamped.BoundingBox()))) {
            why = std::string("In ") + name + ": " + kCornerAtSeam;
            continue;
        }
        ON_NurbsSurface made = surfaceOf(clamped, d, s);
        if (!made.IsPeriodic(d)) {
            why = std::string("The surface could not be made periodic in ") + name + ".";
            continue;
        }
        out = made;
        ++changed;
    }
    if (!changed) {
        r.why = why;
        return r;
    }
    finishSurface(r, *b, n, out, !smooth, tol);
    return r;
}

StructureResult makeNonPeriodic(const ON_Geometry& g, double tol)
{
    StructureResult r;
    std::unique_ptr<ON_NurbsCurve> c;
    ON_NurbsSurface n;
    const ON_Brep* b = nullptr;
    if (!formsOf(g, c, n, b)) {
        r.why = kOnlyCurvesSurfaces;
        return r;
    }
    if (c) {
        if (!c->IsPeriodic()) {
            r.why = "The curve is not periodic.";
            return r;
        }
        ON_NurbsCurve out(*c);
        out.ClampEnd(2);
        finishCurve(r, *c, std::move(out), true);
        return r;
    }
    if (!n.IsPeriodic(0) && !n.IsPeriodic(1)) {
        r.why = "The surface is not periodic.";
        return r;
    }
    ON_NurbsSurface out = n;
    for (int d = 0; d < 2; ++d)
        if (out.IsPeriodic(d)) out.ClampEnd(d, 2);
    finishSurface(r, *b, n, out, true, tol);
    return r;
}

}  // namespace dn
