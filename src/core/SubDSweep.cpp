// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDSweep.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

#include "core/CurveMath.h"

namespace dn {

const wchar_t* const kSubDFriendlyKey = L"DNURBS.SubDFriendly";

namespace {

void fail(std::string* why, const std::string& text)
{
    if (why) *why = text;
}

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

// A direction across `t`: `like` with its part along t taken out, or another axis when that is too short.
ON_3dVector across(const ON_3dVector& t, const ON_3dVector& like)
{
    for (const ON_3dVector& c : {like, ON_3dVector::ZAxis, ON_3dVector::XAxis, ON_3dVector::YAxis}) {
        ON_3dVector v = c - (c * t) * t;
        if (v.Length() > 1e-6) return unit(v);
    }
    return ON_3dVector::XAxis;
}

double signedAngle(const ON_3dVector& from, const ON_3dVector& to, const ON_3dVector& axis)
{
    return std::atan2(ON_CrossProduct(from, to) * axis, from * to);
}

ON_3dPoint centroid(const std::vector<ON_3dPoint>& pts)
{
    ON_3dVector s(0, 0, 0);
    for (const ON_3dPoint& p : pts) s += ON_3dVector(p);
    return pts.empty() ? ON_3dPoint::Origin : ON_3dPoint(s / double(pts.size()));
}

double curveLength(const ON_Curve& c) { return arcLength(c, c.Domain().Min(), c.Domain().Max()); }

// ---- frames along a path

struct Frame {
    ON_3dPoint o;
    ON_3dVector t, n;  // along the path, across it; b = t x n
    ON_3dVector b() const { return ON_CrossProduct(t, n); }
};

ON_3dVector tangentAt(const ON_Curve& c, double t)
{
    ON_3dVector v = c.TangentAt(t);
    if (v.Length() < 1e-12) v = c.PointAt(std::min(c.Domain().Max(), t + 1e-6)) - c.PointAt(std::max(c.Domain().Min(), t - 1e-6));
    return unit(v);
}

// Frames at the parameters (any order). Freeform: carried along without turning about the path (double reflection over
// many small steps); round a closed path (`loop`) the twist left at the end is spread evenly. Roadlike: n is `up` as far
// as it is across the path.
std::vector<Frame> framesAt(const ON_Curve& c, const std::vector<double>& params, SweepFrame kind, const ON_3dVector& up,
                            bool loop)
{
    const ON_Interval dom = c.Domain();
    std::vector<double> dense;
    constexpr int kSteps = 400;
    for (int i = 0; i <= kSteps; ++i) dense.push_back(dom.ParameterAt(double(i) / kSteps));
    dense.insert(dense.end(), params.begin(), params.end());
    std::sort(dense.begin(), dense.end());
    dense.erase(std::unique(dense.begin(), dense.end()), dense.end());
    std::map<double, Frame> at;
    Frame f;
    f.o = c.PointAt(dense[0]);
    f.t = tangentAt(c, dense[0]);
    f.n = across(f.t, up);
    at[dense[0]] = f;
    for (size_t i = 1; i < dense.size(); ++i) {
        Frame g;
        g.o = c.PointAt(dense[i]);
        g.t = tangentAt(c, dense[i]);
        const ON_3dVector v1 = g.o - f.o;
        const double c1 = v1 * v1;
        ON_3dVector rL = f.n, tL = f.t;
        if (c1 > 1e-24) {
            rL = f.n - (2.0 / c1) * (v1 * f.n) * v1;
            tL = f.t - (2.0 / c1) * (v1 * f.t) * v1;
        }
        const ON_3dVector v2 = g.t - tL;
        const double c2 = v2 * v2;
        g.n = c2 > 1e-24 ? rL - (2.0 / c2) * (v2 * rL) * v2 : rL;
        g.n = across(g.t, g.n);
        at[dense[i]] = g;
        f = g;
    }
    if (kind == SweepFrame::Freeform && loop && c.IsClosed()) {
        const Frame& first = at.begin()->second;
        const Frame& last = at.rbegin()->second;
        const double twist = signedAngle(last.n, first.n, last.t);
        for (auto& [t, g] : at) {
            const double s = dom.NormalizedParameterAt(t);
            g.n.Rotate(twist * s, g.t);
        }
    }
    std::vector<Frame> out;
    for (double t : params) {
        Frame g = at[t];
        if (kind == SweepFrame::Roadlike) {
            const ON_3dVector v = up - (up * g.t) * g.t;
            if (v.Length() > 1e-6) g.n = unit(v);
        }
        out.push_back(g);
    }
    return out;
}

// Parameters at fractions of the length along a curve.
std::vector<double> paramsAtFractions(const ON_Curve& c, const std::vector<double>& fractions)
{
    const double L = curveLength(c);
    std::vector<double> lengths;
    for (double f : fractions) lengths.push_back(f * L);
    return parametersAtLengths(c, lengths);
}

double fractionAt(const ON_Curve& c, double t)
{
    const double L = curveLength(c);
    return L > 0 ? arcLength(c, c.Domain().Min(), t) / L : 0;
}

// The fractions where the rings go: `segments` + 1 from end to end, or `segments` round a loop.
std::vector<double> ringFractions(int segments, bool loop)
{
    std::vector<double> f;
    const int n = loop ? segments : segments + 1;
    for (int i = 0; i < n; ++i) f.push_back(double(i) / segments);
    return f;
}

// ---- sections

// `cur` put in the order that follows `prev` best (each relative to its middle): a closed ring may start at any of its
// points and run either way, an open one either way.
void alignTo(const std::vector<ON_3dVector>& prev, std::vector<ON_3dVector>& cur, bool closed)
{
    const size_t n = cur.size();
    if (n != prev.size() || n == 0) return;
    const ON_3dVector pc = std::accumulate(prev.begin(), prev.end(), ON_3dVector(0, 0, 0)) / double(n);
    const ON_3dVector cc = std::accumulate(cur.begin(), cur.end(), ON_3dVector(0, 0, 0)) / double(n);
    auto cost = [&](const std::vector<ON_3dVector>& c) {
        double s = 0;
        for (size_t j = 0; j < n; ++j) s += ((c[j] - cc) - (prev[j] - pc)).LengthSquared();
        return s;
    };
    std::vector<ON_3dVector> best = cur;
    double bestCost = cost(cur);
    for (int dir = 0; dir < 2; ++dir) {
        std::vector<ON_3dVector> base = cur;
        if (dir == 1) std::reverse(base.begin(), base.end());
        const size_t shifts = closed ? n : 1;
        for (size_t k = 0; k < shifts; ++k) {
            std::vector<ON_3dVector> c(n);
            for (size_t j = 0; j < n; ++j) c[j] = base[(j + k) % n];
            const double v = cost(c);
            if (v < bestCost - 1e-12) {
                bestCost = v;
                best = c;
            }
        }
    }
    cur = best;
}

struct Sections {
    std::vector<std::vector<ON_3dPoint>> pts;
    bool closed = false, control = true;
    std::string note;
};

bool takeSections(const std::vector<const ON_Curve*>& curves, int pointCount, Sections& out, std::string& error)
{
    if (curves.empty()) {
        error = "Select at least one cross-section curve.";
        return false;
    }
    std::vector<SectionPoints> sp;
    for (const ON_Curve* c : curves) sp.push_back(sectionPoints(*c, std::max(2, pointCount)));
    out.closed = sp[0].closed;
    size_t most = 0;
    bool same = true;
    for (const SectionPoints& s : sp) {
        if (s.closed != out.closed) {
            error = "The cross-sections must be all closed or all open.";
            return false;
        }
        most = std::max(most, s.pts.size());
        same = same && s.pts.size() == sp[0].pts.size();
        out.control = out.control && s.control;
    }
    if (most < (out.closed ? 3u : 2u)) {
        error = "A cross-section has too few points.";
        return false;
    }
    if (!same) {
        for (size_t k = 0; k < sp.size(); ++k) sp[k].pts = evenPoints(*curves[k], int(most));
        out.control = false;
        out.note = "The cross-sections had different numbers of points; each was divided into " + std::to_string(most) + ".";
    }
    for (SectionPoints& s : sp) out.pts.push_back(std::move(s.pts));
    return true;
}

// Local coordinates of the sections, laid out in order; each lined up with the one before.
using Coords = std::vector<ON_3dVector>;
void alignAll(std::vector<Coords>& c, bool closed)
{
    for (size_t k = 1; k < c.size(); ++k) alignTo(c[k - 1], c[k], closed);
}

// The section's coordinates at `s` (0..1 along the path) among sections at `at` (in order): the nearest ones mixed by
// how far it is between them; round a loop the last mixes into the first.
Coords coordsAt(const std::vector<Coords>& c, const std::vector<double>& at, double s, bool loop)
{
    const size_t K = c.size();
    if (K == 1) return c[0];
    auto mix = [&](const Coords& a, const Coords& b, double w) {
        Coords out(a.size());
        for (size_t j = 0; j < a.size(); ++j) out[j] = (1 - w) * a[j] + w * b[j];
        return out;
    };
    if (!loop) {
        if (s <= at.front()) return c.front();
        if (s >= at.back()) return c.back();
    }
    for (size_t k = 0; k + 1 < K; ++k)
        if (s >= at[k] && s <= at[k + 1]) return mix(c[k], c[k + 1], at[k + 1] > at[k] ? (s - at[k]) / (at[k + 1] - at[k]) : 0);
    // Round a loop, between the last and the first.
    const double span = at.front() + 1 - at.back();
    const double into = s >= at.back() ? s - at.back() : s + 1 - at.back();
    return mix(c.back(), c.front(), span > 0 ? into / span : 0);
}

// Orders sections by where they sit along the path (keeping their coordinates with them).
void sortByPlace(std::vector<Coords>& c, std::vector<double>& at)
{
    std::vector<size_t> order(c.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return at[a] < at[b]; });
    std::vector<Coords> c2;
    std::vector<double> a2;
    for (size_t k : order) c2.push_back(c[k]), a2.push_back(at[k]);
    c = std::move(c2);
    at = std::move(a2);
}

SubDMade finish(std::vector<std::vector<ON_3dPoint>> rings, const Sections& sec, bool loop, const SubDSweepOptions& o)
{
    SubDMade m;
    m.note = sec.note;
    SubDNet net = netOfRings(rings, sec.closed, loop, sec.closed && !loop ? o.cap : SubDEnd::None);
    m.subd = subdOfNetFitted(net, o.interpolate && !sec.control, &m.error);
    if (m.subd) {
        m.rings = int(rings.size());
        m.ringPoints = rings.empty() ? 0 : int(rings[0].size());
    } else if (m.error.empty()) {
        m.error = "The SubD could not be made from these curves.";
    }
    return m;
}

// Gaussian elimination with partial pivoting; false when singular.
bool solve(std::vector<std::vector<double>> A, std::vector<std::vector<double>>& B)
{
    const size_t n = A.size();
    for (size_t c = 0; c < n; ++c) {
        size_t p = c;
        for (size_t r = c + 1; r < n; ++r)
            if (std::abs(A[r][c]) > std::abs(A[p][c])) p = r;
        if (std::abs(A[p][c]) < 1e-14) return false;
        std::swap(A[p], A[c]);
        std::swap(B[p], B[c]);
        for (size_t r = 0; r < n; ++r) {
            if (r == c) continue;
            const double f = A[r][c] / A[c][c];
            if (f == 0) continue;
            for (size_t k = c; k < n; ++k) A[r][k] -= f * A[c][k];
            for (size_t k = 0; k < B[r].size(); ++k) B[r][k] -= f * B[c][k];
        }
    }
    for (size_t r = 0; r < n; ++r)
        for (double& v : B[r]) v /= A[r][r];
    return true;
}

bool uniformKnots(const ON_NurbsCurve& c, bool periodic)
{
    const int kc = c.KnotCount();
    const int from = periodic ? 0 : 2, to = periodic ? kc - 1 : kc - 3;
    if (!periodic) {
        if (c.m_knot[0] != c.m_knot[2] || c.m_knot[kc - 1] != c.m_knot[kc - 3]) return false;
    }
    if (to <= from) return false;
    const double step = c.m_knot[from + 1] - c.m_knot[from];
    if (!(step > 0)) return false;
    for (int i = from; i < to; ++i)
        if (std::abs((c.m_knot[i + 1] - c.m_knot[i]) - step) > 1e-9 * step) return false;
    return true;
}

}  // namespace

// ---- SubD-friendly curves

bool isSubDFriendly(const ON_Curve& c)
{
    ON_wString v;
    if (!c.GetUserString(kSubDFriendlyKey, v) || v.IsEmpty()) return false;
    const auto* n = ON_NurbsCurve::Cast(&c);
    if (!n || n->Degree() != 3 || n->IsRational() || n->CVCount() < 4) return false;
    return uniformKnots(*n, n->IsPeriodic());
}

std::vector<ON_3dPoint> friendlyPoints(const ON_NurbsCurve& c)
{
    std::vector<ON_3dPoint> pts;
    const int n = c.IsPeriodic() ? c.CVCount() - c.Degree() : c.CVCount();
    for (int i = 0; i < n; ++i) {
        ON_3dPoint p;
        c.GetCV(i, p);
        pts.push_back(p);
    }
    return pts;
}

int suggestedFriendlyPoints(const ON_Curve& c)
{
    ON_NurbsCurve n;
    int cv = 4;
    if (c.GetNurbForm(n)) cv = n.IsPeriodic() ? n.CVCount() - n.Degree() : n.CVCount();
    if (c.IsLinear()) cv = 4;
    // Kinks and tight bends want a few more points than a smooth curve of the same control points.
    if (n.Degree() == 1 && cv > 2) cv = cv * 2;
    return std::clamp(cv, 4, 64);
}

std::unique_ptr<ON_NurbsCurve> subdFriendlyCurve(const ON_Curve& c, int points, std::string* why)
{
    const bool closed = c.IsClosed();
    const int n = std::clamp(points, 4, 256);
    const double L = curveLength(c);
    if (!(L > 0)) {
        fail(why, "The curve has no length.");
        return nullptr;
    }
    // The uniform cubic curve's structure: clamped at the ends, or periodic.
    const int cvCount = closed ? n + 3 : n;
    auto out = std::make_unique<ON_NurbsCurve>(3, false, 4, cvCount);
    const bool knotsMade = closed ? ON_MakePeriodicUniformKnotVector(4, cvCount, out->m_knot, 1.0)
                                  : ON_MakeClampedUniformKnotVector(4, cvCount, out->m_knot, 1.0);
    if (!knotsMade) {
        fail(why, "The curve could not be made.");
        return nullptr;
    }
    const ON_Interval dom = out->Domain();
    // Basis values: the same knots with point i of an n-dimensional curve the i-th unit vector (a closed curve's
    // repeated points the same unit vectors as the points they repeat).
    ON_NurbsCurve basis(n, false, 4, cvCount);
    for (int i = 0; i < out->KnotCount(); ++i) basis.m_knot[i] = out->m_knot[i];
    for (int i = 0; i < cvCount; ++i) {
        double* cv = basis.CV(i);
        for (int d = 0; d < n; ++d) cv[d] = 0;
        cv[i % n] = 1;
    }
    const int m = std::max(60, 12 * n);
    std::vector<double> fractions;
    for (int k = 0; k < m; ++k) fractions.push_back(closed ? double(k) / m : double(k) / (m - 1));
    const std::vector<double> ts = paramsAtFractions(c, fractions);
    std::vector<std::vector<double>> rows;
    std::vector<ON_3dPoint> target;
    std::vector<double> row(size_t(n), 0.0);
    for (int k = 0; k < m; ++k) {
        basis.Evaluate(dom.ParameterAt(fractions[size_t(k)]), 0, n, row.data());
        rows.push_back(row);
        target.push_back(c.PointAt(ts[size_t(k)]));
    }
    // Least squares; an open curve's end points are fixed.
    std::vector<int> free;
    for (int i = 0; i < n; ++i)
        if (closed || (i != 0 && i != n - 1)) free.push_back(i);
    std::vector<ON_3dPoint> P(size_t(n), ON_3dPoint::Origin);
    if (!closed) {
        P[0] = c.PointAtStart();
        P[size_t(n - 1)] = c.PointAtEnd();
    }
    const size_t F = free.size();
    std::vector<std::vector<double>> A(F, std::vector<double>(F, 0.0)), B(F, std::vector<double>(3, 0.0));
    for (int k = 0; k < m; ++k) {
        const auto& r = rows[size_t(k)];
        ON_3dVector rest = ON_3dVector(target[size_t(k)]);
        if (!closed) rest -= r[0] * ON_3dVector(P[0]) + r[size_t(n - 1)] * ON_3dVector(P[size_t(n - 1)]);
        for (size_t a = 0; a < F; ++a) {
            const double ra = r[size_t(free[a])];
            if (ra == 0) continue;
            for (size_t b = 0; b < F; ++b) A[a][b] += ra * r[size_t(free[b])];
            B[a][0] += ra * rest.x;
            B[a][1] += ra * rest.y;
            B[a][2] += ra * rest.z;
        }
    }
    if (!solve(A, B)) {
        fail(why, "The curve could not be fitted with " + std::to_string(n) + " points.");
        return nullptr;
    }
    for (size_t a = 0; a < F; ++a) P[size_t(free[a])] = ON_3dPoint(B[a][0], B[a][1], B[a][2]);
    for (int i = 0; i < cvCount; ++i) out->SetCV(i, P[size_t(i % n)]);
    out->SetUserString(kSubDFriendlyKey, L"1");
    return out;
}

// ---- sections

std::vector<ON_3dPoint> evenPoints(const ON_Curve& c, int count)
{
    const bool closed = c.IsClosed();
    count = std::max(closed ? 3 : 2, count);
    std::vector<double> fr;
    for (int k = 0; k < count; ++k) fr.push_back(closed ? double(k) / count : double(k) / (count - 1));
    std::vector<ON_3dPoint> pts;
    for (double t : paramsAtFractions(c, fr)) pts.push_back(c.PointAt(t));
    return pts;
}

SectionPoints sectionPoints(const ON_Curve& c, int pointCount)
{
    SectionPoints s;
    s.closed = c.IsClosed();
    if (isSubDFriendly(c)) {
        s.pts = friendlyPoints(*ON_NurbsCurve::Cast(&c));
        s.control = true;
        return s;
    }
    ON_SimpleArray<ON_3dPoint> pl;
    if (c.IsPolyline(&pl) >= 2) {
        for (int i = 0; i < pl.Count(); ++i) s.pts.push_back(pl[i]);
        if (s.closed && s.pts.size() > 1 && s.pts.front().DistanceTo(s.pts.back()) < 1e-12 * (1 + c.BoundingBox().Diagonal().Length()))
            s.pts.pop_back();
        s.control = true;
        return s;
    }
    s.pts = evenPoints(c, pointCount);
    return s;
}

// ---- nets

SubDNet netOfRings(const std::vector<std::vector<ON_3dPoint>>& rings, bool closedRings, bool loop, SubDEnd cap)
{
    SubDNet net;
    const size_t m = rings.size(), n = m ? rings[0].size() : 0;
    for (const auto& r : rings) net.pts.insert(net.pts.end(), r.begin(), r.end());
    auto idx = [&](size_t i, size_t j) { return int((i % m) * n + (j % n)); };
    const size_t along = loop ? m : m - 1, round = closedRings ? n : n - 1;
    for (size_t i = 0; i < along; ++i)
        for (size_t j = 0; j < round; ++j) net.faces.push_back({idx(i, j), idx(i, j + 1), idx(i + 1, j + 1), idx(i + 1, j)});
    const size_t tube = net.faces.size();
    if (cap == SubDEnd::Flat && closedRings && !loop && m >= 2) {
        for (size_t i : {size_t(0), m - 1}) {
            std::vector<int> f;
            for (size_t j = 0; j < n; ++j) f.push_back(idx(i, j));
            for (size_t j = 0; j < n; ++j) net.creases.insert(SubDNet::key(idx(i, j), idx(i, j + 1)));
            net.faces.push_back(f);
        }
    }
    // Open sections: the four corners of the sheet stay sharp.
    if (!closedRings && !loop && m >= 2)
        for (int c : {idx(0, 0), idx(0, n - 1), idx(m - 1, 0), idx(m - 1, n - 1)}) net.corners.insert(c);
    orientFaces(net);
    // Facing away from the rings' middles.
    std::vector<ON_3dPoint> mids;
    for (const auto& r : rings) mids.push_back(centroid(r));
    double out = 0;
    for (size_t f = 0; f < tube; ++f) {
        const size_t i = f / round;
        const ON_3dPoint axis = 0.5 * (mids[i % m] + mids[(i + 1) % m]);
        out += net.normal(int(f)) * (net.center(int(f)) - axis);
    }
    if (out < 0)
        for (auto& f : net.faces) std::reverse(f.begin(), f.end());
    return net;
}

std::unique_ptr<ON_SubD> subdOfNetFitted(const SubDNet& net, bool fit, std::string* why, const std::vector<char>* fitOnly)
{
    auto s = subdOfNet(net, nullptr, why);
    if (!s || !fit) return s;
    // As the round primitives: every control point moved by how far its limit point is from where the net put it, a
    // few rounds (the limit point weighs the point itself most, so this settles quickly).
    std::vector<const ON_SubDVertex*> vs;
    for (size_t i = 0; i < net.pts.size(); ++i) vs.push_back(s->VertexFromId(unsigned(i + 1)));
    if (std::find(vs.begin(), vs.end(), nullptr) != vs.end()) return s;
    for (int round = 0; round < 24; ++round) {
        std::vector<ON_3dPoint> next;
        double worst = 0;
        for (size_t i = 0; i < vs.size(); ++i) {
            if (fitOnly && i < fitOnly->size() && !(*fitOnly)[i]) {
                next.push_back(vs[i]->ControlNetPoint());
                continue;
            }
            const ON_3dVector d = net.pts[i] - vs[i]->SurfacePoint();
            worst = std::max(worst, d.Length());
            next.push_back(vs[i]->ControlNetPoint() + d);
        }
        for (size_t i = 0; i < vs.size(); ++i) const_cast<ON_SubDVertex*>(vs[i])->SetControlNetPoint(next[i], true);
        s->ClearEvaluationCache();
        if (worst < 1e-10) break;
    }
    return s;
}

// ---- SubDSweep1

SubDMade subdSweep1(const ON_Curve& path, const std::vector<const ON_Curve*>& sections, const SubDSweepOptions& o)
{
    SubDMade fail;
    Sections sec;
    if (!takeSections(sections, o.pointCount, sec, fail.error)) return fail;
    const bool loop = o.closed && path.IsClosed();
    const int S = std::clamp(o.pathSegments, loop ? 3 : 1, 256);
    // Each section in the frame at the point of the path nearest it.
    std::vector<double> place, at;
    for (const auto& p : sec.pts) {
        const ON_3dPoint mid = centroid(p);
        const double t = closestParameter(path, mid);
        place.push_back(t);
        at.push_back(fractionAt(path, t));
    }
    const std::vector<double> fr = ringFractions(S, loop);
    std::vector<double> ringParams = paramsAtFractions(path, fr);
    std::vector<double> all = place;
    all.insert(all.end(), ringParams.begin(), ringParams.end());
    const std::vector<Frame> frames = framesAt(path, all, o.frame, o.up, loop);
    std::vector<Coords> coords;
    for (size_t k = 0; k < sec.pts.size(); ++k) {
        const Frame& f = frames[k];
        const ON_3dVector b = f.b();
        Coords c;
        for (const ON_3dPoint& p : sec.pts[k]) {
            const ON_3dVector d = p - f.o;
            c.push_back(ON_3dVector(d * f.n, d * b, d * f.t));
        }
        coords.push_back(std::move(c));
    }
    sortByPlace(coords, at);
    alignAll(coords, sec.closed);
    std::vector<std::vector<ON_3dPoint>> rings;
    for (size_t i = 0; i < fr.size(); ++i) {
        const Frame& f = frames[place.size() + i];
        const ON_3dVector b = f.b();
        std::vector<ON_3dPoint> r;
        for (const ON_3dVector& c : coordsAt(coords, at, fr[i], loop)) r.push_back(f.o + c.x * f.n + c.y * b + c.z * f.t);
        rings.push_back(std::move(r));
    }
    return finish(std::move(rings), sec, loop, o);
}

// ---- SubDSweep2

SubDMade subdSweep2(const ON_Curve& path1, const ON_Curve& path2, const std::vector<const ON_Curve*>& sections,
                    const SubDSweepOptions& o)
{
    SubDMade fail;
    Sections sec;
    if (!takeSections(sections, o.pointCount, sec, fail.error)) return fail;
    const bool loop = o.closed && path1.IsClosed() && path2.IsClosed();
    // The second path turned to run the same way as the first.
    std::unique_ptr<ON_Curve> second(path2.DuplicateCurve());
    if (!loop) {
        const ON_3dPoint a0 = path1.PointAtStart(), a1 = path1.PointAtEnd(), b0 = second->PointAtStart(), b1 = second->PointAtEnd();
        if (a0.DistanceTo(b1) + a1.DistanceTo(b0) < a0.DistanceTo(b0) + a1.DistanceTo(b1)) second->Reverse();
    } else {
        // Closed paths: the same way round (their directions compared across from the first path's start), the
        // second's seam across from the first's.
        const double s0 = closestParameter(*second, path1.PointAtStart());
        if (tangentAt(path1, path1.Domain().Min()) * tangentAt(*second, s0) < 0) second->Reverse();
        const double seam = closestParameter(*second, path1.PointAtStart());
        second->ChangeClosedCurveSeam(seam);
    }
    const ON_Curve& r2 = *second;
    const int S = std::clamp(o.pathSegments, loop ? 3 : 1, 256);
    // The frame between the two paths at a fraction of the way along: from the first path's point to the second's.
    struct Span {
        ON_3dPoint a;
        ON_3dVector x, y, z;
        double d = 0;
    };
    auto spanAt = [&](double t1, double t2) {
        Span s;
        s.a = path1.PointAt(t1);
        const ON_3dPoint b = r2.PointAt(t2);
        s.x = b - s.a;
        s.d = s.x.Length();
        s.x = s.d > 0 ? s.x / s.d : ON_3dVector::XAxis;
        const ON_3dVector along = unit(tangentAt(path1, t1) + tangentAt(r2, t2));
        s.z = across(s.x, along);
        s.y = ON_CrossProduct(s.z, s.x);
        return s;
    };
    std::vector<Coords> coords;
    std::vector<double> at;
    for (const auto& p : sec.pts) {
        // The section's end nearest the first path sits on it, the other on the second.
        ON_3dPoint e0 = p.front(), e1 = p.back();
        if (sec.closed) {
            e0 = *std::min_element(p.begin(), p.end(), [&](const ON_3dPoint& u, const ON_3dPoint& v) {
                return u.DistanceTo(path1.PointAt(closestParameter(path1, u))) < v.DistanceTo(path1.PointAt(closestParameter(path1, v)));
            });
            e1 = *std::min_element(p.begin(), p.end(), [&](const ON_3dPoint& u, const ON_3dPoint& v) {
                return u.DistanceTo(r2.PointAt(closestParameter(r2, u))) < v.DistanceTo(r2.PointAt(closestParameter(r2, v)));
            });
        } else {
            const double d01 = e0.DistanceTo(path1.PointAt(closestParameter(path1, e0))) + e1.DistanceTo(r2.PointAt(closestParameter(r2, e1)));
            const double d10 = e1.DistanceTo(path1.PointAt(closestParameter(path1, e1))) + e0.DistanceTo(r2.PointAt(closestParameter(r2, e0)));
            if (d10 < d01) std::swap(e0, e1);
        }
        const double t1 = closestParameter(path1, e0);
        const double f = fractionAt(path1, t1);
        const double t2 = paramsAtFractions(r2, {f})[0];
        Span s = spanAt(t1, t2);
        // Measured from the section's own ends (they may sit a little off the paths).
        s.a = e0;
        s.x = e1 - e0;
        s.d = s.x.Length();
        if (!(s.d > 0)) {
            fail.error = "A cross-section's ends must touch the two paths.";
            return fail;
        }
        s.x = s.x / s.d;
        s.z = across(s.x, s.z);
        s.y = ON_CrossProduct(s.z, s.x);
        Coords c;
        for (const ON_3dPoint& q : p) {
            const ON_3dVector v = q - s.a;
            c.push_back(ON_3dVector(v * s.x, v * s.y, v * s.z) / s.d);
        }
        coords.push_back(std::move(c));
        at.push_back(f);
    }
    sortByPlace(coords, at);
    alignAll(coords, sec.closed);
    const std::vector<double> fr = ringFractions(S, loop);
    const std::vector<double> p1 = paramsAtFractions(path1, fr), p2 = paramsAtFractions(r2, fr);
    std::vector<std::vector<ON_3dPoint>> rings;
    for (size_t i = 0; i < fr.size(); ++i) {
        const Span s = spanAt(p1[i], p2[i]);
        std::vector<ON_3dPoint> r;
        for (const ON_3dVector& c : coordsAt(coords, at, fr[i], loop)) r.push_back(s.a + s.d * (c.x * s.x + c.y * s.y + c.z * s.z));
        rings.push_back(std::move(r));
    }
    return finish(std::move(rings), sec, loop, o);
}

// ---- SubDLoft

SubDMade subdLoft(const std::vector<const ON_Curve*>& sections, const SubDSweepOptions& o)
{
    SubDMade fail;
    if (sections.size() < 2) {
        fail.error = "Select at least two cross-section curves.";
        return fail;
    }
    Sections sec;
    if (!takeSections(sections, o.pointCount, sec, fail.error)) return fail;
    const bool loop = o.closed && sections.size() >= 3;
    std::vector<Coords> c;
    for (const auto& p : sec.pts) c.emplace_back(p.begin(), p.end());
    alignAll(c, sec.closed);
    std::vector<std::vector<ON_3dPoint>> rings;
    for (const Coords& r : c) rings.emplace_back(r.begin(), r.end());
    return finish(std::move(rings), sec, loop, o);
}

}  // namespace dn
