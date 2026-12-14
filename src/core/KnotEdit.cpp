// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "KnotEdit.h"

#include <algorithm>
#include <cmath>

#include "core/ControlPoints.h"
#include "core/OffsetSrf.h"

namespace dn {

namespace {

const char* const kWeights = "This object has weights (a circle-based shape): Rebuild it first.";

using Row = std::vector<ON_3dPoint>;

// A spline along one direction: order, control point count and knots (openNURBS's convention: no extra end knots).
struct Spline {
    int order = 0, count = 0;
    std::vector<double> knots;
    int degree() const { return order - 1; }
    void basis(double t, int& k, std::vector<double>& N) const
    {
        k = ON_NurbsSpanIndex(order, count, knots.data(), t, 0, 0);
        N.assign(size_t(order * order), 0.0);
        ON_EvaluateNurbsBasis(order, knots.data() + k, t, N.data());
        N.resize(size_t(order));
    }
    ON_3dPoint value(const Row& cvs, double t) const
    {
        int k;
        std::vector<double> N;
        basis(t, k, N);
        ON_3dVector sum = ON_3dVector::ZeroVector;
        for (int i = 0; i < order; ++i) sum += N[size_t(i)] * ON_3dVector(cvs[size_t(k + i)]);
        return ON_3dPoint(sum);
    }
};

Spline splineOf(const ON_NurbsCurve& c)
{
    Spline s;
    s.order = c.Order();
    s.count = c.CVCount();
    s.knots.assign(c.Knot(), c.Knot() + c.KnotCount());
    return s;
}

Spline splineOf(const ON_NurbsSurface& n, int dir)
{
    Spline s;
    s.order = n.Order(dir);
    s.count = n.CVCount(dir);
    s.knots.assign(n.Knot(dir), n.Knot(dir) + n.KnotCount(dir));
    return s;
}

std::vector<double> distinctInterior(const Spline& s)
{
    std::vector<double> out;
    const double lo = s.knots[size_t(s.order - 2)], hi = s.knots[size_t(s.count - 1)];
    for (double k : s.knots)
        if (k > lo && k < hi && (out.empty() || k > out.back())) out.push_back(k);
    return out;
}

bool sameKnot(double a, double b, const Spline& s)
{
    return std::abs(a - b) <= 1e-9 * (s.knots.back() - s.knots.front());
}

int multiplicity(const Spline& s, double t)
{
    return int(std::count_if(s.knots.begin(), s.knots.end(), [&](double k) { return sameKnot(k, t, s); }));
}

bool checkInsert(const Spline& s, double t, bool& raised, std::string& why)
{
    const double lo = s.knots[size_t(s.order - 2)], hi = s.knots[size_t(s.count - 1)];
    if (t <= lo || t >= hi) {
        why = "A knot cannot be added at an end.";
        return false;
    }
    const int m = multiplicity(s, t);
    raised = m > 0;
    if (m >= std::max(1, s.degree() - 1)) {
        why = "That knot cannot be repeated any more.";
        return false;
    }
    return true;
}

// Symmetric positive matrix, factored once and solved for many rows.
class Normal {
public:
    explicit Normal(int n) : m_n(n), m_a(size_t(n * n), 0.0) {}
    double& at(int r, int c) { return m_a[size_t(r * m_n + c)]; }
    bool factor()
    {
        for (int i = 0; i < m_n; ++i)
            for (int j = 0; j <= i; ++j) {
                double sum = at(i, j);
                for (int k = 0; k < j; ++k) sum -= at(i, k) * at(j, k);
                if (i == j) {
                    if (sum <= 1e-14) return false;
                    at(i, i) = std::sqrt(sum);
                } else {
                    at(i, j) = sum / at(j, j);
                }
            }
        return true;
    }
    void solve(std::vector<ON_3dVector>& b)
    {
        for (int i = 0; i < m_n; ++i) {
            ON_3dVector sum = b[size_t(i)];
            for (int j = 0; j < i; ++j) sum -= at(i, j) * b[size_t(j)];
            b[size_t(i)] = sum / at(i, i);
        }
        for (int i = m_n - 1; i >= 0; --i) {
            ON_3dVector sum = b[size_t(i)];
            for (int j = i + 1; j < m_n; ++j) sum -= at(j, i) * b[size_t(j)];
            b[size_t(i)] = sum / at(i, i);
        }
    }

private:
    int m_n;
    std::vector<double> m_a;
};

// Fits rows of `from` onto the spline `to`: the unknown new control points are [first, last); the rest are worked out
// by `known`. What matters is only the part of the parameter range [lo, hi].
class RowFit {
public:
    RowFit(const Spline& from, const Spline& to, int first, int last, double lo, double hi)
        : m_from(from), m_to(to), m_first(first), m_last(last), m_normal(std::max(0, last - first))
    {
        // Several samples in every span of either spline.
        std::vector<double> stops{lo, hi};
        for (const auto* s : {&from, &to})
            for (double k : s->knots)
                if (k > lo && k < hi) stops.push_back(k);
        std::sort(stops.begin(), stops.end());
        stops.erase(std::unique(stops.begin(), stops.end()), stops.end());
        for (size_t i = 0; i + 1 < stops.size(); ++i)
            for (int j = 0; j < 24; ++j) m_ts.push_back(stops[i] + (stops[i + 1] - stops[i]) * (j + 0.5) / 24);
        const int n = m_last - m_first;
        std::vector<double> N;
        for (double t : m_ts) {
            int k;
            m_to.basis(t, k, N);
            for (int a = 0; a < m_to.order; ++a)
                for (int b = 0; b < m_to.order; ++b) {
                    const int r = k + a - m_first, c = k + b - m_first;
                    if (r >= 0 && r < n && c >= 0 && c < n) m_normal.at(r, c) += N[size_t(a)] * N[size_t(b)];
                }
        }
        m_ok = n == 0 || m_normal.factor();
    }
    bool ok() const { return m_ok; }
    // `row` holds the old control points; `out` arrives with the known new ones filled in and gets the unknown ones.
    double fit(const Row& row, Row& out)
    {
        const int n = m_last - m_first;
        if (n > 0) {
            std::vector<ON_3dVector> rhs(static_cast<size_t>(n), ON_3dVector::ZeroVector);
            std::vector<double> N;
            for (double t : m_ts) {
                int k;
                m_to.basis(t, k, N);
                ON_3dVector v(m_from.value(row, t));
                for (int a = 0; a < m_to.order; ++a) {
                    const int i = k + a;
                    if (i < m_first || i >= m_last) v -= N[size_t(a)] * ON_3dVector(out[size_t(i)]);
                }
                for (int a = 0; a < m_to.order; ++a) {
                    const int r = k + a - m_first;
                    if (r >= 0 && r < n) rhs[size_t(r)] += N[size_t(a)] * v;
                }
            }
            m_normal.solve(rhs);
            for (int i = 0; i < n; ++i) out[size_t(m_first + i)] = ON_3dPoint(rhs[size_t(i)]);
        }
        double far = 0;
        for (double t : m_ts) far = std::max(far, m_from.value(row, t).DistanceTo(m_to.value(out, t)));
        return far;
    }

private:
    Spline m_from, m_to;
    int m_first, m_last;
    Normal m_normal;
    std::vector<double> m_ts;
    bool m_ok = true;
};

// What taking one knot out does: the new spline, and which new control points have to be worked out again.
struct Removal {
    Spline to;
    int first = 0, last = 0;
    double lo = 0, hi = 0;
};

bool planRemoval(const Spline& s, double t, Removal& plan, std::string& why)
{
    const double lo = s.knots[size_t(s.order - 2)], hi = s.knots[size_t(s.count - 1)];
    if (t <= lo || t >= hi) {
        why = "The knots at the ends cannot be removed.";
        return false;
    }
    const int m = multiplicity(s, t);
    if (m == 0) {
        why = "There is no knot there.";
        return false;
    }
    if (s.count <= s.order) {
        why = "This has as few control points as its degree allows.";
        return false;
    }
    int r = -1;  // the last copy of the knot
    for (int i = 0; i < int(s.knots.size()); ++i)
        if (sameKnot(s.knots[size_t(i)], t, s)) r = i;
    plan.to = s;
    plan.to.count = s.count - 1;
    plan.to.knots.erase(plan.to.knots.begin() + r);
    plan.first = r + 1 - s.degree();
    plan.last = r + 1 - m;
    plan.lo = s.knots[size_t(std::max(0, plan.first - 1))];
    plan.hi = s.knots[size_t(std::min(int(s.knots.size()) - 1, plan.last + s.degree()))];
    return true;
}

void copyKnown(const Removal& p, const Row& row, Row& out)
{
    out.assign(row.size() - 1, ON_3dPoint::Origin);
    for (int i = 0; i < p.first; ++i) out[size_t(i)] = row[size_t(i)];
    for (int i = p.last; i < int(out.size()); ++i) out[size_t(i)] = row[size_t(i + 1)];
}

// The new spline for a lower degree on the same number of control points, spread as the old ones were.
Spline lowered(const Spline& s, int degree)
{
    std::vector<double> greville(static_cast<size_t>(s.count));
    for (int i = 0; i < s.count; ++i) {
        double sum = 0;
        for (int j = 0; j < s.degree(); ++j) sum += s.knots[size_t(i + j)];
        greville[size_t(i)] = sum / s.degree();
    }
    Spline to;
    to.order = degree + 1;
    to.count = s.count;
    to.knots.assign(size_t(to.count + degree - 1), 0.0);
    const double lo = s.knots[size_t(s.order - 2)], hi = s.knots[size_t(s.count - 1)];
    for (int i = 0; i < degree; ++i) {
        to.knots[size_t(i)] = lo;
        to.knots[to.knots.size() - 1 - size_t(i)] = hi;
    }
    for (int j = 0; j < to.count - degree - 1; ++j) {
        double sum = 0;
        for (int i = 1; i <= degree; ++i) sum += greville[size_t(j + i)];
        to.knots[size_t(degree + j)] = sum / degree;
    }
    return to;
}

Row curveRow(const ON_NurbsCurve& c)
{
    Row r(static_cast<size_t>(c.CVCount()));
    for (int i = 0; i < c.CVCount(); ++i) c.GetCV(i, r[size_t(i)]);
    return r;
}

ON_NurbsCurve curveFrom(const ON_NurbsCurve& old, const Spline& to, const Row& cvs)
{
    ON_NurbsCurve c(old.Dimension(), false, to.order, to.count);
    for (int i = 0; i < int(to.knots.size()); ++i) c.SetKnot(i, to.knots[size_t(i)]);
    for (int i = 0; i < to.count; ++i) c.SetCV(i, cvs[size_t(i)]);
    return c;
}

Row surfaceRow(const ON_NurbsSurface& s, int dir, int index)
{
    Row r(static_cast<size_t>(s.CVCount(dir)));
    for (int i = 0; i < s.CVCount(dir); ++i)
        if (dir == 0) s.GetCV(i, index, r[size_t(i)]);
        else s.GetCV(index, i, r[size_t(i)]);
    return r;
}

ON_NurbsSurface surfaceFrom(const ON_NurbsSurface& old, int dir, const Spline& to, const std::vector<Row>& rows)
{
    const int other = 1 - dir;
    ON_NurbsSurface s(old.Dimension(), false, dir == 0 ? to.order : old.Order(0), dir == 1 ? to.order : old.Order(1),
                      dir == 0 ? to.count : old.CVCount(0), dir == 1 ? to.count : old.CVCount(1));
    for (int i = 0; i < int(to.knots.size()); ++i) s.SetKnot(dir, i, to.knots[size_t(i)]);
    for (int i = 0; i < old.KnotCount(other); ++i) s.SetKnot(other, i, old.Knot(other, i));
    for (int r = 0; r < int(rows.size()); ++r)
        for (int i = 0; i < to.count; ++i) {
            if (dir == 0) s.SetCV(i, r, rows[size_t(r)][size_t(i)]);
            else s.SetCV(r, i, rows[size_t(r)][size_t(i)]);
        }
    return s;
}

void clampBoth(ON_NurbsCurve& c)
{
    if (!c.IsClamped(2)) c.ClampEnd(2);
}

void clampBoth(ON_NurbsSurface& s, int dir)
{
    if (!s.IsClamped(dir, 2)) s.ClampEnd(dir, 2);
}

bool lowerRows(const Spline& from, const Spline& to, const std::vector<Row>& rows, std::vector<Row>& out, double& deviation, std::string& why)
{
    RowFit fit(from, to, 1, to.count - 1, from.knots[size_t(from.order - 2)], from.knots[size_t(from.count - 1)]);
    if (!fit.ok()) {
        why = "The lower degree could not be fitted.";
        return false;
    }
    deviation = 0;
    out.resize(rows.size());
    for (size_t r = 0; r < rows.size(); ++r) {
        out[r].assign(size_t(to.count), ON_3dPoint::Origin);
        out[r].front() = rows[r].front();
        out[r].back() = rows[r].back();
        deviation = std::max(deviation, fit.fit(rows[r], out[r]));
    }
    return true;
}

}  // namespace

std::string knotEditRefusal(const ON_Geometry& g)
{
    if (const auto* c = ON_Curve::Cast(&g)) {
        const auto n = curveForm(*c);
        if (!n) return "This curve cannot be changed.";
        return n->IsPeriodic() ? "This curve is periodic: Rebuild it first." : "";
    }
    const auto* b = ON_Brep::Cast(&g);
    if (!b) return "Pick a curve or a surface.";
    if (b->m_F.Count() != 1) return "A polysurface cannot be changed: Explode it first.";
    ON_NurbsSurface n;
    if (!surfaceForm(*b, n)) return "This surface cannot be changed.";
    if (n.IsPeriodic(0) || n.IsPeriodic(1)) return "This surface is periodic: Rebuild it first.";
    return "";
}

std::unique_ptr<ON_NurbsCurve> curveForm(const ON_Curve& c)
{
    auto n = std::make_unique<ON_NurbsCurve>();
    if (!c.GetNurbForm(*n)) return nullptr;
    n->SetDomain(c.Domain().Min(), c.Domain().Max());
    return n;
}

bool surfaceForm(const ON_Brep& b, ON_NurbsSurface& out)
{
    if (b.m_F.Count() != 1 || !b.m_F[0].SurfaceOf() || !b.m_F[0].SurfaceOf()->GetNurbForm(out)) return false;
    const ON_Surface* s = b.m_F[0].SurfaceOf();
    out.SetDomain(0, s->Domain(0).Min(), s->Domain(0).Max());
    out.SetDomain(1, s->Domain(1).Min(), s->Domain(1).Max());
    return true;
}

std::unique_ptr<ON_Brep> brepWithForm(const ON_Brep& b, const ON_NurbsSurface& n, double tol)
{
    if (b.IsSurface()) {
        auto out = std::make_unique<ON_Brep>();
        ON_Surface* made = new ON_NurbsSurface(n);
        if (!out->Create(made)) {
            delete made;
            return nullptr;
        }
        if (b.m_F[0].m_bRev) out->Flip();
        return out;
    }
    return replaceSurface(b, std::unique_ptr<ON_Surface>(new ON_NurbsSurface(n)), tol);
}

std::vector<double> interiorKnots(const ON_NurbsCurve& c) { return distinctInterior(splineOf(c)); }
std::vector<double> interiorKnots(const ON_NurbsSurface& s, int dir) { return distinctInterior(splineOf(s, dir)); }

bool insertKnot(ON_NurbsCurve& c, double t, bool& raised, std::string& why)
{
    const Spline before = splineOf(c);
    if (!checkInsert(before, t, raised, why)) return false;
    if (!c.InsertKnot(t, multiplicity(before, t) + 1)) {  // the multiplicity it should end up with
        why = "The knot could not be added.";
        return false;
    }
    return true;
}

bool insertKnot(ON_NurbsSurface& s, int dir, double t, bool& raised, std::string& why)
{
    const Spline before = splineOf(s, dir);
    if (!checkInsert(before, t, raised, why)) return false;
    if (!s.InsertKnot(dir, t, multiplicity(before, t) + 1)) {
        why = "The knot could not be added.";
        return false;
    }
    return true;
}

bool removeKnot(ON_NurbsCurve& c, double t, double& deviation, std::string& why)
{
    if (c.IsRational()) {
        why = kWeights;
        return false;
    }
    clampBoth(c);
    const Spline from = splineOf(c);
    Removal plan;
    if (!planRemoval(from, t, plan, why)) return false;
    RowFit fit(from, plan.to, plan.first, plan.last, plan.lo, plan.hi);
    if (!fit.ok()) {
        why = "The knot could not be removed.";
        return false;
    }
    const Row row = curveRow(c);
    Row out;
    copyKnown(plan, row, out);
    deviation = fit.fit(row, out);
    c = curveFrom(c, plan.to, out);
    return true;
}

bool removeKnot(ON_NurbsSurface& s, int dir, double t, double& deviation, std::string& why)
{
    if (s.IsRational()) {
        why = kWeights;
        return false;
    }
    clampBoth(s, dir);
    const Spline from = splineOf(s, dir);
    Removal plan;
    if (!planRemoval(from, t, plan, why)) return false;
    RowFit fit(from, plan.to, plan.first, plan.last, plan.lo, plan.hi);
    if (!fit.ok()) {
        why = "The knot could not be removed.";
        return false;
    }
    const int rows = s.CVCount(1 - dir);
    std::vector<Row> out(static_cast<size_t>(rows));
    deviation = 0;
    for (int r = 0; r < rows; ++r) {
        const Row row = surfaceRow(s, dir, r);
        copyKnown(plan, row, out[size_t(r)]);
        deviation = std::max(deviation, fit.fit(row, out[size_t(r)]));
    }
    s = surfaceFrom(s, dir, plan.to, out);
    return true;
}

namespace {

// The interior knot closest to where control point i pulls.
bool knotNearPoint(const Spline& s, int i, double& knot)
{
    double sum = 0;
    for (int j = 0; j < s.degree(); ++j) sum += s.knots[size_t(i + j)];
    const double at = sum / s.degree();
    bool found = false;
    double best = 1e300;
    for (double k : distinctInterior(s))
        if (std::abs(k - at) < best) {
            best = std::abs(k - at);
            knot = k;
            found = true;
        }
    return found;
}

}  // namespace

DeletedPoints deleteControlPoints(const ON_Geometry& g, const std::vector<int>& indices, double tol)
{
    DeletedPoints out;
    out.why = knotEditRefusal(g);
    if (!out.why.empty()) return out;
    std::string endNote;
    const char* const kNoEnd = "The control points at the ends cannot be deleted.";
    if (const auto* curve = ON_Curve::Cast(&g)) {
        auto c = curveForm(*curve);
        if (!c) return out;
        std::vector<int> order(indices);
        std::sort(order.rbegin(), order.rend());
        const int last = c->CVCount() - 1;
        for (int i : order) {
            if (i <= 0 || i >= last) {
                endNote = kNoEnd;
                continue;
            }
            double knot = 0, dev = 0;
            if (!knotNearPoint(splineOf(*c), i, knot)) {
                endNote = "There are no more control points that can be deleted.";
                break;
            }
            if (!removeKnot(*c, knot, dev, out.why)) break;
            ++out.removed;
            out.deviation += dev;
        }
        if (out.removed == 0) {
            if (out.why.empty()) out.why = endNote;
            return out;
        }
        out.why = endNote;
        out.geometry = std::move(c);
        return out;
    }
    const auto* b = ON_Brep::Cast(&g);
    ON_NurbsSurface n;
    int nu = 0, nv = 0;
    std::vector<int> index;
    if (!b || !surfaceForm(*b, n) || !controlPointGrid(g, nu, nv, index)) return out;
    std::vector<char> chosen(static_cast<size_t>(*std::max_element(index.begin(), index.end()) + 1), 0);
    for (int i : indices)
        if (i >= 0 && i < int(chosen.size())) chosen[size_t(i)] = 1;
    std::vector<int> whole[2];  // the rows with every point chosen, by the parameter they are spaced along
    for (int i = 0; i < nu; ++i) {
        bool all = true;
        for (int j = 0; j < nv; ++j) all = all && chosen[size_t(index[size_t(i + j * nu)])];
        if (all) whole[0].push_back(i);
    }
    for (int j = 0; j < nv; ++j) {
        bool all = true;
        for (int i = 0; i < nu; ++i) all = all && chosen[size_t(index[size_t(i + j * nu)])];
        if (all) whole[1].push_back(j);
    }
    if (whole[0].empty() && whole[1].empty()) {
        out.why = "On a surface, select a whole row of control points to delete (SelU or SelV).";
        return out;
    }
    for (int dir = 0; dir < 2 && out.why.empty(); ++dir) {
        const int count = n.CVCount(dir);
        for (auto it = whole[dir].rbegin(); it != whole[dir].rend(); ++it) {
            if (*it == 0 || *it == count - 1) {
                endNote = "The rows at the edges cannot be deleted.";
                continue;
            }
            double knot = 0, dev = 0;
            if (!knotNearPoint(splineOf(n, dir), *it, knot)) {
                endNote = "There are no more rows that can be deleted.";
                break;
            }
            if (!removeKnot(n, dir, knot, dev, out.why)) break;
            ++out.removed;
            out.deviation += dev;
        }
    }
    if (out.removed == 0) {
        if (out.why.empty()) out.why = endNote;
        return out;
    }
    out.why = endNote;
    auto made = brepWithForm(*b, n, tol);
    if (!made) {
        out.why = "The surface could not be changed.";
        return out;
    }
    out.geometry = std::move(made);
    return out;
}

bool changeDegree(ON_NurbsCurve& c, int degree, double& deviation, std::string& why)
{
    deviation = 0;
    if (degree < 1 || degree > 11) {
        why = "The degree must be from 1 to 11.";
        return false;
    }
    if (degree == c.Degree()) return true;
    if (degree > c.Degree()) {
        if (!c.IncreaseDegree(degree)) {
            why = "The degree could not be raised.";
            return false;
        }
        return true;
    }
    if (c.IsRational()) {
        why = kWeights;
        return false;
    }
    clampBoth(c);
    const Spline from = splineOf(c), to = lowered(from, degree);
    std::vector<Row> out;
    if (!lowerRows(from, to, {curveRow(c)}, out, deviation, why)) return false;
    c = curveFrom(c, to, out[0]);
    return true;
}

bool changeDegree(ON_NurbsSurface& s, int dir, int degree, double& deviation, std::string& why)
{
    deviation = 0;
    if (degree < 1 || degree > 11) {
        why = "The degree must be from 1 to 11.";
        return false;
    }
    if (degree == s.Degree(dir)) return true;
    if (degree > s.Degree(dir)) {
        if (!s.IncreaseDegree(dir, degree)) {
            why = "The degree could not be raised.";
            return false;
        }
        return true;
    }
    if (s.IsRational()) {
        why = kWeights;
        return false;
    }
    clampBoth(s, dir);
    const Spline from = splineOf(s, dir), to = lowered(from, degree);
    std::vector<Row> rows;
    for (int r = 0; r < s.CVCount(1 - dir); ++r) rows.push_back(surfaceRow(s, dir, r));
    std::vector<Row> out;
    if (!lowerRows(from, to, rows, out, deviation, why)) return false;
    s = surfaceFrom(s, dir, to, out);
    return true;
}

}  // namespace dn
