// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Freehand curves (docs/commands/sketch_curve.md, batch 19).
#include "core/SketchCurve.h"

#include <algorithm>
#include <cmath>

#include "core/CrvOnSrf.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Meshing.h"
#include "core/Rebuild.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

double scaleOf(const std::vector<ON_3dPoint>& pts)
{
    ON_BoundingBox bb;
    for (const auto& p : pts) bb.Set(p, true);
    return bb.IsValid() ? std::max(1.0, bb.Diagonal().Length()) : 1.0;
}

// Points with consecutive repeats left out (and, closed, a last one back at the first).
std::vector<ON_3dPoint> distinct(const std::vector<ON_3dPoint>& pts, bool closed)
{
    const double eps = 1e-10 * scaleOf(pts);
    std::vector<ON_3dPoint> out;
    for (const auto& p : pts)
        if (p.IsValid() && (out.empty() || p.DistanceTo(out.back()) > eps)) out.push_back(p);
    if (closed && out.size() > 1 && out.back().DistanceTo(out.front()) <= eps) out.pop_back();
    return out;
}

// Running chord lengths (closed: with the closing chord as one more), from 0.
std::vector<double> chords(const std::vector<ON_3dPoint>& pts, bool closed)
{
    std::vector<double> T{0};
    for (size_t i = 1; i < pts.size(); ++i) T.push_back(T.back() + pts[i].DistanceTo(pts[i - 1]));
    if (closed) T.push_back(T.back() + pts.front().DistanceTo(pts.back()));
    return T;
}

// The parameter of the curve's point nearest p, by Newton from `seed` (kept in the domain; a closed curve goes round).
double nearParam(const ON_Curve& c, const ON_3dPoint& p, double seed)
{
    const ON_Interval d = c.Domain();
    const bool closed = c.IsClosed();
    double t = seed;
    for (int it = 0; it < 8; ++it) {
        ON_3dPoint P;
        ON_3dVector D1, D2;
        if (!c.Ev2Der(t, P, D1, D2)) break;
        const ON_3dVector r = P - p;
        const double f = r * D1, df = D1 * D1 + r * D2;
        if (std::abs(df) < 1e-300) break;
        const double step = f / (df > 0 ? df : D1 * D1);
        t -= step;
        if (closed) {
            if (t < d.Min()) t += d.Length();
            if (t > d.Max()) t -= d.Length();
        } else {
            t = std::clamp(t, d.Min(), d.Max());
        }
        if (std::abs(step) < 1e-12 * (1 + d.Length())) break;
    }
    return c.PointAt(t).DistanceTo(p) <= c.PointAt(seed).DistanceTo(p) ? t : seed;
}

// The farthest any point lies from the curve, each looked for near its own parameter.
double deviationSeeded(const ON_Curve& c, const std::vector<ON_3dPoint>& pts, const std::vector<double>& params)
{
    double dev = 0;
    for (size_t k = 0; k < pts.size(); ++k) {
        const double t = nearParam(c, pts[k], params[k]);
        dev = std::max(dev, c.PointAt(t).DistanceTo(pts[k]));
    }
    return dev;
}

// Solves A x = b for three right-hand sides (Gaussian elimination with partial pivoting); false when singular.
bool solveDense(std::vector<double> A, std::vector<ON_3dVector>& b, int n)
{
    for (int c = 0; c < n; ++c) {
        int piv = c;
        for (int r = c + 1; r < n; ++r)
            if (std::abs(A[size_t(r * n + c)]) > std::abs(A[size_t(piv * n + c)])) piv = r;
        if (std::abs(A[size_t(piv * n + c)]) < 1e-14) return false;
        if (piv != c) {
            for (int k = 0; k < n; ++k) std::swap(A[size_t(c * n + k)], A[size_t(piv * n + k)]);
            std::swap(b[size_t(c)], b[size_t(piv)]);
        }
        for (int r = c + 1; r < n; ++r) {
            const double f = A[size_t(r * n + c)] / A[size_t(c * n + c)];
            if (f == 0) continue;
            for (int k = c; k < n; ++k) A[size_t(r * n + k)] -= f * A[size_t(c * n + k)];
            b[size_t(r)] = b[size_t(r)] - f * b[size_t(c)];
        }
    }
    for (int r = n - 1; r >= 0; --r) {
        ON_3dVector s = b[size_t(r)];
        for (int k = r + 1; k < n; ++k) s = s - A[size_t(r * n + k)] * b[size_t(k)];
        b[size_t(r)] = s / A[size_t(r * n + r)];
    }
    return true;
}

// A periodic uniform cubic with n control points fitted by least squares to pts at ts (in [0, n)).
std::unique_ptr<ON_NurbsCurve> fitPeriodic(const std::vector<ON_3dPoint>& pts, const std::vector<double>& ts, int n)
{
    std::vector<double> A(size_t(n * n), 0.0);
    std::vector<ON_3dVector> b(size_t(n), ON_3dVector::ZeroVector);
    for (size_t k = 0; k < pts.size(); ++k) {
        const double t = ts[k];
        const int i = std::clamp(int(std::floor(t)), 0, n - 1);
        const double s = t - i, s2 = s * s, s3 = s2 * s;
        const double B[4] = {(1 - s) * (1 - s) * (1 - s) / 6, (3 * s3 - 6 * s2 + 4) / 6, (-3 * s3 + 3 * s2 + 3 * s + 1) / 6, s3 / 6};
        int idx[4];
        for (int j = 0; j < 4; ++j) idx[j] = (i + j) % n;
        for (int a = 0; a < 4; ++a) {
            b[size_t(idx[a])] = b[size_t(idx[a])] + B[a] * ON_3dVector(pts[k]);
            for (int c = 0; c < 4; ++c) A[size_t(idx[a] * n + idx[c])] += B[a] * B[c];
        }
    }
    // A touch of smoothing (neighbouring control points pulled together) keeps it solvable where few points lie.
    double diag = 0;
    for (int i = 0; i < n; ++i) diag = std::max(diag, A[size_t(i * n + i)]);
    const double lam = 1e-9 * std::max(diag, 1e-300);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        A[size_t(i * n + i)] += lam, A[size_t(j * n + j)] += lam;
        A[size_t(i * n + j)] -= lam, A[size_t(j * n + i)] -= lam;
    }
    if (!solveDense(std::move(A), b, n)) return nullptr;
    std::vector<ON_3dPoint> P;
    for (const auto& v : b) P.emplace_back(v);
    auto c = std::make_unique<ON_NurbsCurve>();
    if (!c->CreatePeriodicUniformNurbs(3, 4, n, P.data(), 1.0)) return nullptr;
    return c;
}

// The fewest control points (from `least` to `most`) for which make(n) lies within tol: doubling, then halving the
// gap. The finest tried when none does.
template <class Make>
std::unique_ptr<ON_NurbsCurve> fewestWithin(int least, int most, double tol, Make make)
{
    std::unique_ptr<ON_NurbsCurve> best;
    int good = 0, bad = least - 1;
    for (int n = least;; n = std::min(most, std::max(n + 1, n * 2))) {
        double dev = 0;
        auto c = make(n, dev);
        if (c && dev <= tol) {
            good = n, best = std::move(c);
            break;
        }
        bad = n;
        if (c) best = std::move(c);
        if (n >= most) return best;
    }
    while (good - bad > 1) {
        const int mid = (good + bad) / 2;
        double dev = 0;
        auto c = make(mid, dev);
        if (c && dev <= tol) good = mid, best = std::move(c);
        else bad = mid;
    }
    return best;
}

}  // namespace

std::vector<ON_3dPoint> thinStroke(const std::vector<ON_3dPoint>& pts, double step)
{
    std::vector<ON_3dPoint> out;
    for (size_t i = 0; i < pts.size(); ++i) {
        if (!pts[i].IsValid()) continue;
        if (out.empty() || pts[i].DistanceTo(out.back()) >= step) out.push_back(pts[i]);
        else if (i + 1 == pts.size() && out.size() > 1) out.back() = pts[i];
        else if (i + 1 == pts.size() && pts[i].DistanceTo(out.back()) > 0) out.push_back(pts[i]);
    }
    return out;
}

std::unique_ptr<ON_NurbsCurve> fitSketch(const std::vector<ON_3dPoint>& input, bool closed, double tol)
{
    const std::vector<ON_3dPoint> pts = distinct(input, closed);
    const int m = int(pts.size());
    if (m < (closed ? 3 : 2)) return nullptr;
    const std::vector<double> T = chords(pts, closed);
    if (!(T.back() > 0)) return nullptr;
    tol = std::max(tol, 1e-9 * scaleOf(pts));
    if (!closed) {
        if (m == 2) {
            auto c = std::make_unique<ON_NurbsCurve>();
            ON_LineCurve(pts[0], pts[1]).GetNurbForm(*c);
            return c;
        }
        std::vector<double> ts;
        for (double x : T) ts.push_back(x / T.back());
        if (m == 3) return fitCurveToSamples(ts, pts, 3, 2);
        // At most half as many control points as points: a least-squares fit, not an interpolation that overshoots.
        return fewestWithin(4, std::max(4, m / 2), tol, [&](int n, double& dev) {
            auto c = fitCurveToSamples(ts, pts, n, 3);
            if (c) {
                const ON_Interval d = c->Domain();
                std::vector<double> seeds;
                for (double t : ts) seeds.push_back(d.ParameterAt(t));
                dev = deviationSeeded(*c, pts, seeds);
            }
            return c;
        });
    }
    // Closed: periodic, the closing chord counted in the parameters.
    return fewestWithin(std::min(4, m), std::max(std::min(4, m), m / 2), tol, [&](int n, double& dev) {
        std::vector<double> ts;
        for (int k = 0; k < m; ++k) ts.push_back(n * T[size_t(k)] / T.back());
        auto c = n >= 3 ? fitPeriodic(pts, ts, n) : nullptr;
        if (c) {
            const ON_Interval d = c->Domain();
            std::vector<double> seeds;
            for (double t : ts) seeds.push_back(d.ParameterAt(t / n));
            dev = deviationSeeded(*c, pts, seeds);
        }
        return c;
    });
}

double sketchDeviation(const ON_Curve& c, const std::vector<ON_3dPoint>& pts)
{
    double dev = 0;
    for (const auto& p : pts) dev = std::max(dev, c.PointAt(closestParameter(c, p)).DistanceTo(p));
    return dev;
}

bool sketchShouldClose(const std::vector<ON_3dPoint>& pts, double closeDistance)
{
    if (pts.size() < 4 || !(closeDistance > 0)) return false;
    if (pts.front().DistanceTo(pts.back()) > closeDistance) return false;
    double len = 0;
    for (size_t i = 1; i < pts.size(); ++i) len += pts[i].DistanceTo(pts[i - 1]);
    return len >= 4 * closeDistance;
}

ON_3dPoint sketchPlanePoint(const ON_Plane& cplane, const ON_Line& ray)
{
    ON_3dVector d = ray.to - ray.from;
    if (!d.Unitize()) return ON_3dPoint::UnsetPoint;
    ON_3dVector n = cplane.zaxis;
    ON_3dPoint o = cplane.origin;
    if (std::abs(d * n) < std::sin(6 * ON_PI / 180)) n = d;  // edge on: the plane facing the view
    const double dn = d * n;
    if (std::abs(dn) < 1e-12) return ON_3dPoint::UnsetPoint;
    const double t = ((o - ray.from) * n) / dn;
    return ray.from + t * d;
}

namespace {
std::optional<double> rayTri(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b,
                             const ON_3dPoint& c)
{
    const ON_3dVector e1 = b - a, e2 = c - a;
    const ON_3dVector p = ON_CrossProduct(d, e2);
    const double det = e1 * p;
    if (std::abs(det) < 1e-300) return std::nullopt;
    const double inv = 1 / det;
    const ON_3dVector s = o - a;
    const double u = (s * p) * inv;
    if (u < -1e-9 || u > 1 + 1e-9) return std::nullopt;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = (d * q) * inv;
    if (v < -1e-9 || u + v > 1 + 1e-9) return std::nullopt;
    const double t = (e2 * q) * inv;
    if (t < 0) return std::nullopt;
    return t;
}
}  // namespace

std::optional<ON_3dPoint> rayHitMesh(const ON_Mesh& m, const ON_Line& ray, int* face)
{
    const ON_3dVector d = ray.to - ray.from;
    if (d.IsZero()) return std::nullopt;
    const bool dbl = m.HasDoublePrecisionVertices();
    auto V = [&](int i) { return dbl ? m.m_dV[i] : ON_3dPoint(m.m_V[i]); };
    double best = ON_DBL_MAX;
    int bestFace = -1;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        auto test = [&](int a, int b, int c) {
            if (const auto h = rayTri(ray.from, d, V(a), V(b), V(c)); h && *h < best) best = *h, bestFace = f;
        };
        test(F.vi[0], F.vi[1], F.vi[2]);
        if (F.vi[3] != F.vi[2]) test(F.vi[0], F.vi[2], F.vi[3]);
    }
    if (bestFace < 0) return std::nullopt;
    if (face) *face = bestFace;
    return ray.from + best * d;
}

std::optional<ON_3dPoint> rayHitDisplayMesh(const DisplayMesh& m, const ON_Line& ray)
{
    const ON_3dVector d = ray.to - ray.from;
    if (d.IsZero()) return std::nullopt;
    double best = ON_DBL_MAX;
    const auto& V = m.vertices;
    for (const auto& F : m.faces) {
        auto test = [&](int a, int b, int c) {
            if (const auto h = rayTri(ray.from, d, V[size_t(a)], V[size_t(b)], V[size_t(c)]); h && *h < best) best = *h;
        };
        test(F[0], F[1], F[2]);
        if (F[3] != F[2]) test(F[0], F[2], F[3]);
    }
    if (best == ON_DBL_MAX) return std::nullopt;
    return ray.from + best * d;
}

std::optional<SurfaceHit> rayHitFace(const ON_BrepFace& f, const DisplayMesh& mesh, const ON_Line& ray)
{
    const auto near = rayHitDisplayMesh(mesh, ray);
    if (!near) return std::nullopt;
    double u = 0, v = 0;
    nearestOnSurface(f, *near, u, v);
    // Newton on S(u, v) = from + t d: the mesh's place made exact.
    ON_3dVector d = ray.to - ray.from;
    if (!d.Unitize()) return std::nullopt;
    double t = (*near - ray.from) * d;
    const ON_Interval du = f.Domain(0), dv = f.Domain(1);
    double bu = u, bv = v;
    for (int it = 0; it < 12; ++it) {
        ON_3dPoint P;
        ON_3dVector Su, Sv;
        if (!f.Ev1Der(u, v, P, Su, Sv)) break;
        const ON_3dVector r = P - (ray.from + t * d);
        if (r.Length() < 1e-12 * (1 + ON_3dVector(P).Length())) {
            bu = u, bv = v;
            break;
        }
        // [Su Sv -d] (du dv dt) = -r
        const ON_3dVector c0 = Su, c1 = Sv, c2 = -d;
        const double det = c0 * ON_CrossProduct(c1, c2);
        if (std::abs(det) < 1e-300) break;
        const double x = -r * ON_CrossProduct(c1, c2) / det;
        const double y = c0 * ON_CrossProduct(-r, c2) / det;
        const double z = c0 * ON_CrossProduct(c1, -r) / det;
        u += x, v += y, t += z;
        if (!f.IsClosed(0)) u = std::clamp(u, du.Min(), du.Max());
        if (!f.IsClosed(1)) v = std::clamp(v, dv.Min(), dv.Max());
        bu = u, bv = v;
    }
    // Kept only when it stayed near the mesh's place (else the mesh's own nearest point on the surface).
    const ON_3dPoint exact = f.PointAt(bu, bv);
    const double off = exact.DistanceTo(*near);
    double mu = 0, mv = 0;
    const double meshOff = nearestOnSurface(f, *near, mu, mv);
    if (off > 10 * std::max(meshOff, 1e-6 * (1 + ON_3dVector(*near).Length()))) bu = mu, bv = mv;
    return SurfaceHit{ON_2dPoint(bu, bv), f.PointAt(bu, bv)};
}

std::unique_ptr<ON_Curve> sketchOnSurface(const ON_BrepFace& s, const std::vector<ON_3dPoint>& pts,
                                          const std::vector<ON_2dPoint>& uv, bool closed, double fitTol, double tol)
{
    if (pts.size() < 2 || uv.size() != pts.size()) return nullptr;
    // Fitted in space (the stroke's points lie on the surface), not in (u, v): near a pole or across a seam the
    // stroke's (u, v) can swing far for a short way on the surface.
    const auto g = fitSketch(pts, closed, fitTol);
    if (!g) return nullptr;
    // Laid on the face as Pull lays a curve on it (fewer control points for the same tolerance).
    if (const ON_Brep* b = s.Brep()) {
        std::unique_ptr<ON_Brep> one(b->DuplicateFace(s.m_face_index, false));
        if (one) {
            auto pieces = pullCurve(*g, *one, tol);
            // Across a seam Pull gives a piece each side: joined into one curve again.
            std::unique_ptr<ON_Curve> laid;
            if (pieces.size() == 1) {
                laid = std::move(pieces[0]);
            } else if (pieces.size() > 1) {
                std::vector<const ON_Curve*> in;
                for (const auto& p : pieces) in.push_back(p.get());
                JoinResult j = joinCurves(in, std::max(tol, 1e-6));
                if (j.curves.size() == 1 && j.used[0].size() == pieces.size()) {
                    auto n = std::make_unique<ON_NurbsCurve>();
                    if (j.curves[0]->GetNurbForm(*n)) laid = std::move(n);
                }
            }
            if (laid && laid->IsClosed() == closed) {
                // A closed one starts wherever Pull's pieces did; an open one runs as the stroke did.
                if (!closed && laid->PointAtStart().DistanceTo(g->PointAtStart()) > laid->PointAtEnd().DistanceTo(g->PointAtStart()))
                    laid->Reverse();
                if (closed || (laid->PointAtStart().DistanceTo(g->PointAtStart()) <= fitTol + tol &&
                               laid->PointAtEnd().DistanceTo(g->PointAtEnd()) <= fitTol + tol))
                    return laid;
            }
        }
    }
    const ON_Interval gd = g->Domain();
    // Else each place of the fit laid on the surface, starting from the (u, v) of the stroke's point nearest it.
    std::vector<double> T{0};
    for (size_t i = 1; i < pts.size(); ++i) T.push_back(T.back() + pts[i].DistanceTo(pts[i - 1]));
    if (!(T.back() > 0)) return nullptr;
    UvPath path = [&](double t, ON_2dPoint& out) {
        const ON_3dPoint q = g->PointAt(gd.ParameterAt(t));
        const double at = std::clamp(t, 0.0, 1.0) * T.back();
        size_t k = size_t(std::lower_bound(T.begin(), T.end(), at) - T.begin());
        k = std::min(k, pts.size() - 1);
        if (k > 0 && pts[k - 1].DistanceTo(q) < pts[k].DistanceTo(q)) --k;
        double u = uv[k].x, v = uv[k].y;
        nearestOnSurfaceNear(s, q, u, v);
        out = ON_2dPoint(u, v);
        return true;
    };
    return fitCurveOnSurface(s, path, {0.0, 1.0}, closed, tol);
}

std::vector<ON_3dPoint> pullStrokeToMesh(const ON_Mesh& m, const std::vector<ON_3dPoint>& pts, double step)
{
    std::vector<ON_3dPoint> out;
    if (pts.empty() || !(step > 0)) return pts;
    out.push_back(nearestOnMesh(m, pts.front()).point);
    for (size_t i = 1; i < pts.size(); ++i) {
        const double len = pts[i].DistanceTo(pts[i - 1]);
        const int k = std::min(64, std::max(1, int(std::ceil(len / step))));
        for (int j = 1; j <= k; ++j) {
            const ON_3dPoint q = pts[i - 1] + (pts[i] - pts[i - 1]) * (double(j) / k);
            const MeshNearest n = nearestOnMesh(m, q);
            out.push_back(n.face >= 0 ? n.point : q);
        }
    }
    return out;
}

}  // namespace dn
