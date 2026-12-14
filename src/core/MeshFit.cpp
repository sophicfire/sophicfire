// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39N: fitting basic shapes to mesh regions (see MeshFit.h).
#include "MeshFit.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <numeric>

namespace dn {

namespace {

constexpr double kDeg = ON_PI / 180.0;

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}
std::string pt(const ON_3dPoint& p) { return "(" + num(p.x) + ", " + num(p.y) + ", " + num(p.z) + ")"; }
std::string vec(const ON_3dVector& v) { return "(" + num(v.x) + ", " + num(v.y) + ", " + num(v.z) + ")"; }

ON_3dPoint vtx(const ON_Mesh& m, int i) { return m.m_V[i]; }

ON_3dVector faceNormalArea(const ON_Mesh& m, int f, double* area = nullptr)
{
    const ON_MeshFace& fc = m.m_F[f];
    const ON_3dPoint a = vtx(m, fc.vi[0]), b = vtx(m, fc.vi[1]), c = vtx(m, fc.vi[2]), d = vtx(m, fc.vi[3]);
    ON_3dVector n = ON_CrossProduct(c - a, fc.IsQuad() ? d - b : c - b);
    if (!fc.IsQuad()) n = ON_CrossProduct(b - a, c - a);
    const double len = n.Length();
    if (area) *area = 0.5 * len;
    return len > 0 ? n / len : ON_3dVector::ZeroVector;
}

ON_3dPoint faceCentre(const ON_Mesh& m, int f)
{
    const ON_MeshFace& fc = m.m_F[f];
    const int n = fc.IsQuad() ? 4 : 3;
    ON_3dPoint c(0, 0, 0);
    for (int k = 0; k < n; ++k) c += vtx(m, fc.vi[k]);
    return c / n;
}

// Symmetric 3x3 eigen decomposition (Jacobi): values ascending, vectors as columns.
void eigen3(double a[3][3], double val[3], ON_3dVector vecs[3])
{
    double v[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int sweep = 0; sweep < 50; ++sweep) {
        const double off = std::abs(a[0][1]) + std::abs(a[0][2]) + std::abs(a[1][2]);
        if (off < 1e-30) break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                if (std::abs(a[p][q]) < 1e-300) continue;
                const double theta = 0.5 * (a[q][q] - a[p][p]) / a[p][q];
                const double t = (theta >= 0 ? 1 : -1) / (std::abs(theta) + std::sqrt(theta * theta + 1));
                const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 3; ++k) {
                    const double akp = a[k][p], akq = a[k][q];
                    a[k][p] = c * akp - s * akq;
                    a[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double apk = a[p][k], aqk = a[q][k];
                    a[p][k] = c * apk - s * aqk;
                    a[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double vkp = v[k][p], vkq = v[k][q];
                    v[k][p] = c * vkp - s * vkq;
                    v[k][q] = s * vkp + c * vkq;
                }
            }
    }
    int order[3] = {0, 1, 2};
    std::sort(order, order + 3, [&](int i, int j) { return a[i][i] < a[j][j]; });
    for (int k = 0; k < 3; ++k) {
        val[k] = a[order[k]][order[k]];
        vecs[k] = ON_3dVector(v[0][order[k]], v[1][order[k]], v[2][order[k]]);
        vecs[k].Unitize();
    }
}

// Solves the n x n system A x = b (Gaussian elimination with pivoting). False when singular.
bool solve(std::vector<double> A, std::vector<double> b, int n, std::vector<double>& x)
{
    for (int c = 0; c < n; ++c) {
        int p = c;
        for (int r = c + 1; r < n; ++r)
            if (std::abs(A[size_t(r * n + c)]) > std::abs(A[size_t(p * n + c)])) p = r;
        if (std::abs(A[size_t(p * n + c)]) < 1e-300) return false;
        if (p != c) {
            for (int k = 0; k < n; ++k) std::swap(A[size_t(c * n + k)], A[size_t(p * n + k)]);
            std::swap(b[size_t(c)], b[size_t(p)]);
        }
        for (int r = c + 1; r < n; ++r) {
            const double f = A[size_t(r * n + c)] / A[size_t(c * n + c)];
            for (int k = c; k < n; ++k) A[size_t(r * n + k)] -= f * A[size_t(c * n + k)];
            b[size_t(r)] -= f * b[size_t(c)];
        }
    }
    x.assign(size_t(n), 0);
    for (int r = n - 1; r >= 0; --r) {
        double s = b[size_t(r)];
        for (int k = r + 1; k < n; ++k) s -= A[size_t(r * n + k)] * x[size_t(k)];
        x[size_t(r)] = s / A[size_t(r * n + r)];
    }
    for (double v : x)
        if (!std::isfinite(v)) return false;
    return true;
}

// The region's samples: its vertices (each once) with their share of the region's area, and its faces' normals and areas.
struct Samples {
    std::vector<ON_3dPoint> p;
    std::vector<double> w;
    std::vector<ON_3dVector> fn;
    std::vector<double> fa;
    std::vector<ON_3dPoint> fc;
    double area = 0;
    ON_3dPoint centroid;
    ON_BoundingBox box;
};

Samples samplesOf(const ON_Mesh& m, const std::vector<int>& faces)
{
    Samples s;
    std::map<int, size_t> index;
    for (int f : faces) {
        if (f < 0 || f >= m.FaceCount()) continue;
        double a = 0;
        const ON_3dVector n = faceNormalArea(m, f, &a);
        if (a <= 0) continue;
        s.fn.push_back(n);
        s.fa.push_back(a);
        s.fc.push_back(faceCentre(m, f));
        s.area += a;
        const ON_MeshFace& fc = m.m_F[f];
        const int k = fc.IsQuad() ? 4 : 3;
        for (int j = 0; j < k; ++j) {
            auto [it, fresh] = index.emplace(fc.vi[j], s.p.size());
            if (fresh) {
                s.p.push_back(vtx(m, fc.vi[j]));
                s.w.push_back(0);
            }
            s.w[it->second] += a / k;
        }
    }
    ON_3dVector c(0, 0, 0);
    double W = 0;
    for (size_t i = 0; i < s.p.size(); ++i) {
        c += s.w[i] * ON_3dVector(s.p[i]);
        W += s.w[i];
        s.box.Set(s.p[i], true);
    }
    s.centroid = W > 0 ? ON_3dPoint(c / W) : ON_3dPoint::Origin;
    // Weights normalised to a mean of 1.
    if (W > 0)
        for (double& w : s.w) w *= double(s.w.size()) / W;
    return s;
}

// Levenberg-Marquardt on residuals r_i(x) (weighted by sqrt(w_i)), numeric Jacobian. Returns the parameters.
std::vector<double> levenberg(std::vector<double> x, const std::function<double(const std::vector<double>&, size_t)>& resid,
                              const Samples& s, const std::vector<size_t>& use, const std::vector<double>& steps, int iterations = 30)
{
    const int k = int(x.size());
    auto cost = [&](const std::vector<double>& xx) {
        double c = 0;
        for (size_t i : use) {
            const double r = resid(xx, i);
            c += s.w[i] * r * r;
        }
        return std::isfinite(c) ? c : 1e300;
    };
    double lambda = 1e-3, now = cost(x);
    std::vector<double> J(static_cast<size_t>(k), 0.0);
    for (int it = 0; it < iterations; ++it) {
        std::vector<double> JtJ(size_t(k * k), 0), Jtr(size_t(k), 0);
        for (size_t i : use) {
            const double r0 = resid(x, i);
            for (int j = 0; j < k; ++j) {
                std::vector<double> xx = x;
                xx[size_t(j)] += steps[size_t(j)];
                J[size_t(j)] = (resid(xx, i) - r0) / steps[size_t(j)];
            }
            for (int a = 0; a < k; ++a) {
                Jtr[size_t(a)] -= s.w[i] * J[size_t(a)] * r0;
                for (int b = 0; b < k; ++b) JtJ[size_t(a * k + b)] += s.w[i] * J[size_t(a)] * J[size_t(b)];
            }
        }
        bool better = false;
        for (int tries = 0; tries < 8 && !better; ++tries) {
            std::vector<double> A = JtJ;
            for (int a = 0; a < k; ++a) A[size_t(a * k + a)] *= (1 + lambda), A[size_t(a * k + a)] += 1e-12;
            std::vector<double> dx;
            if (!solve(A, Jtr, k, dx)) {
                lambda *= 10;
                continue;
            }
            std::vector<double> xn = x;
            for (int a = 0; a < k; ++a) xn[size_t(a)] += dx[size_t(a)];
            const double c = cost(xn);
            if (c < now) {
                const double gain = now - c;
                x = xn;
                now = c;
                lambda = std::max(lambda * 0.3, 1e-9);
                better = true;
                if (gain < 1e-14 * (1 + now)) return x;
            } else lambda *= 10;
        }
        if (!better) break;
    }
    return x;
}

// Two unit vectors square to `a` and each other.
void frameOf(const ON_3dVector& a, ON_3dVector& e1, ON_3dVector& e2)
{
    e1.PerpendicularTo(a);
    e1.Unitize();
    e2 = ON_CrossProduct(a, e1);
    e2.Unitize();
}

void errorsOf(ShapeFit& f, const Samples& s, const std::function<double(const ON_3dPoint&)>& dist)
{
    double sum = 0, sq = 0, mx = 0, W = 0;
    for (size_t i = 0; i < s.p.size(); ++i) {
        const double d = std::abs(dist(s.p[i]));
        sum += s.w[i] * d;
        sq += s.w[i] * d * d;
        W += s.w[i];
        mx = std::max(mx, d);
    }
    f.meanError = W > 0 ? sum / W : 0;
    f.rmsError = W > 0 ? std::sqrt(sq / W) : 0;
    f.maxError = mx;
}

std::vector<size_t> sampleIndices(const Samples& s, size_t most = 12000)
{
    std::vector<size_t> use;
    const size_t step = std::max<size_t>(1, s.p.size() / most);
    for (size_t i = 0; i < s.p.size(); i += step) use.push_back(i);
    return use;
}

// 2D convex hull (monotone chain) of points in the plane, returned in 3D.
std::vector<ON_3dPoint> hullOnPlane(const ON_Plane& pl, const std::vector<ON_3dPoint>& pts)
{
    std::vector<ON_2dPoint> q;
    q.reserve(pts.size());
    for (const ON_3dPoint& p : pts) {
        double u = 0, v = 0;
        pl.ClosestPointTo(p, &u, &v);
        q.emplace_back(u, v);
    }
    std::sort(q.begin(), q.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    q.erase(std::unique(q.begin(), q.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x == b.x && a.y == b.y; }), q.end());
    if (q.size() < 3) return {};
    auto cross = [](const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    std::vector<ON_2dPoint> h(2 * q.size());
    size_t k = 0;
    for (size_t i = 0; i < q.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], q[i]) <= 0) --k;
        h[k++] = q[i];
    }
    for (size_t i = q.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && cross(h[k - 2], h[k - 1], q[i]) <= 0) --k;
        h[k++] = q[i];
    }
    h.resize(k - 1);
    std::vector<ON_3dPoint> out;
    for (const ON_2dPoint& p : h) out.push_back(pl.PointAt(p.x, p.y));
    return out;
}

ShapeFit fitPlane(const Samples& s)
{
    ShapeFit f;
    f.shape = FitShape::Plane;
    double C[3][3] = {};
    for (size_t i = 0; i < s.p.size(); ++i) {
        const ON_3dVector d = s.p[i] - s.centroid;
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) C[a][b] += s.w[i] * d[a] * d[b];
    }
    double val[3];
    ON_3dVector v[3];
    eigen3(C, val, v);
    ON_3dVector n = v[0];
    ON_3dVector mean(0, 0, 0);
    for (size_t i = 0; i < s.fn.size(); ++i) mean += s.fa[i] * s.fn[i];
    if (n * mean < 0) n = -n;  // facing the way the faces do
    f.axis = n;
    f.origin = f.centre = s.centroid;
    f.scale = s.box.Diagonal().Length();
    errorsOf(f, s, [&](const ON_3dPoint& p) { return n * (p - s.centroid); });
    f.outline = hullOnPlane(ON_Plane(s.centroid, n), s.p);
    f.valid = f.outline.size() >= 3;
    if (!f.valid) f.invalidWhy = "the region has no area";
    return f;
}

ShapeFit fitSphere(const Samples& s)
{
    ShapeFit f;
    f.shape = FitShape::Sphere;
    // Algebraic first: |p|^2 + D.p + E = 0.
    std::vector<double> A(16, 0), b(4, 0);
    for (size_t i = 0; i < s.p.size(); ++i) {
        const ON_3dVector p(s.p[i] - s.centroid);
        const double row[4] = {p.x, p.y, p.z, 1};
        const double rhs = -(p * p);
        for (int a = 0; a < 4; ++a) {
            b[size_t(a)] += s.w[i] * row[a] * rhs;
            for (int c = 0; c < 4; ++c) A[size_t(a * 4 + c)] += s.w[i] * row[a] * row[c];
        }
    }
    std::vector<double> x;
    if (!solve(A, b, 4, x)) {
        f.invalidWhy = "no sphere fits";
        return f;
    }
    ON_3dPoint c = s.centroid + ON_3dVector(-x[0] / 2, -x[1] / 2, -x[2] / 2);
    const double r2 = (x[0] * x[0] + x[1] * x[1] + x[2] * x[2]) / 4 - x[3];
    if (r2 <= 0) {
        f.invalidWhy = "no sphere fits";
        return f;
    }
    const double size = s.box.Diagonal().Length();
    std::vector<double> prm = {c.x, c.y, c.z, std::sqrt(r2)};
    const double h = 1e-6 * std::max(size, 1e-9);
    prm = levenberg(prm, [&](const std::vector<double>& q, size_t i) { return (s.p[i] - ON_3dPoint(q[0], q[1], q[2])).Length() - q[3]; }, s,
                    sampleIndices(s), {h, h, h, h});
    f.origin = f.centre = ON_3dPoint(prm[0], prm[1], prm[2]);
    f.radius = std::abs(prm[3]);
    f.scale = f.radius;
    errorsOf(f, s, [&](const ON_3dPoint& p) { return (p - f.origin).Length() - f.radius; });
    f.valid = f.radius < 20 * size;
    if (!f.valid) f.invalidWhy = "its radius would be many times the region's size (it is nearly flat)";
    return f;
}

// The axis the faces' normals are all square to (a cylinder's), or lie at one angle to (a cone's): the direction of least
// spread of the normals about their mean (`centred`) or about zero.
ON_3dVector normalsAxis(const Samples& s, bool centred)
{
    ON_3dVector mean(0, 0, 0);
    double W = 0;
    for (size_t i = 0; i < s.fn.size(); ++i) mean += s.fa[i] * s.fn[i], W += s.fa[i];
    if (W > 0) mean /= W;
    if (!centred) mean = ON_3dVector::ZeroVector;
    double C[3][3] = {};
    for (size_t i = 0; i < s.fn.size(); ++i) {
        const ON_3dVector d = s.fn[i] - mean;
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) C[a][b] += s.fa[i] * d[a] * d[b];
    }
    double val[3];
    ON_3dVector v[3];
    eigen3(C, val, v);
    return v[0];
}

// A circle through 2D points (algebraic): centre and radius.
bool circle2d(const std::vector<ON_2dPoint>& q, const std::vector<double>& w, ON_2dPoint& c, double& r)
{
    std::vector<double> A(9, 0), b(3, 0);
    for (size_t i = 0; i < q.size(); ++i) {
        const double row[3] = {q[i].x, q[i].y, 1};
        const double rhs = -(q[i].x * q[i].x + q[i].y * q[i].y);
        for (int a = 0; a < 3; ++a) {
            b[size_t(a)] += w[i] * row[a] * rhs;
            for (int k = 0; k < 3; ++k) A[size_t(a * 3 + k)] += w[i] * row[a] * row[k];
        }
    }
    std::vector<double> x;
    if (!solve(A, b, 3, x)) return false;
    c = ON_2dPoint(-x[0] / 2, -x[1] / 2);
    const double r2 = c.x * c.x + c.y * c.y - x[2];
    if (r2 <= 0) return false;
    r = std::sqrt(r2);
    return true;
}

void extentAlong(ShapeFit& f, const Samples& s)
{
    double lo = 1e300, hi = -1e300;
    for (const ON_3dPoint& p : s.p) {
        const double t = f.axis * (p - f.origin);
        lo = std::min(lo, t), hi = std::max(hi, t);
    }
    f.from = lo, f.to = hi;
}

ShapeFit fitCylinder(const Samples& s)
{
    ShapeFit f;
    f.shape = FitShape::Cylinder;
    const double size = s.box.Diagonal().Length();
    ON_3dVector a0 = normalsAxis(s, false);
    ON_3dVector e1, e2;
    frameOf(a0, e1, e2);
    std::vector<ON_2dPoint> q;
    for (const ON_3dPoint& p : s.p) q.emplace_back(e1 * (p - s.centroid), e2 * (p - s.centroid));
    ON_2dPoint c2;
    double r0 = 0;
    if (!circle2d(q, s.w, c2, r0)) {
        f.invalidWhy = "no circle fits across the axis";
        return f;
    }
    const ON_3dPoint c0 = s.centroid + c2.x * e1 + c2.y * e2;
    // Parameters: the axis point moved (u, v) across the first axis, the axis tilted (alpha, beta), the radius.
    auto axisOf = [&](const std::vector<double>& q) {
        ON_3dVector a = a0 + q[2] * e1 + q[3] * e2;
        a.Unitize();
        return a;
    };
    auto resid = [&](const std::vector<double>& q, size_t i) {
        const ON_3dPoint o = c0 + q[0] * e1 + q[1] * e2;
        const ON_3dVector a = axisOf(q);
        const ON_3dVector d = s.p[i] - o;
        return (d - (d * a) * a).Length() - q[4];
    };
    const double h = 1e-6 * std::max(size, 1e-9);
    std::vector<double> prm = levenberg({0, 0, 0, 0, r0}, resid, s, sampleIndices(s), {h, h, 1e-7, 1e-7, h});
    f.axis = axisOf(prm);
    if (f.axis * ON_3dVector(0, 0, 1) < -1e-9 || (std::abs(f.axis.z) < 1e-9 && f.axis * ON_3dVector(1, 1, 1) < 0)) f.axis = -f.axis;
    f.origin = c0 + prm[0] * e1 + prm[1] * e2;
    f.radius = std::abs(prm[4]);
    f.scale = f.radius;
    extentAlong(f, s);
    f.origin = f.origin + f.from * f.axis;  // the axis point at the region's start
    f.to -= f.from, f.from = 0;
    f.centre = f.origin + 0.5 * f.to * f.axis;
    errorsOf(f, s, [&](const ON_3dPoint& p) {
        const ON_3dVector d = p - f.origin;
        return (d - (d * f.axis) * f.axis).Length() - f.radius;
    });
    f.valid = f.radius < 20 * size && f.to > 0;
    if (!f.valid) f.invalidWhy = "its radius would be many times the region's size (it is nearly flat)";
    return f;
}

ShapeFit fitCone(const Samples& s)
{
    ShapeFit f;
    f.shape = FitShape::Cone;
    const double size = s.box.Diagonal().Length();
    ON_3dVector a0 = normalsAxis(s, true);
    // The apex: every point's normal is square to the line from the apex to it: sum (n n^T)(c - p) = 0.
    std::vector<double> A(9, 0), b(3, 0);
    for (size_t i = 0; i < s.fn.size(); ++i) {
        const ON_3dVector& n = s.fn[i];
        const double np = n * ON_3dVector(s.fc[i]);
        for (int r = 0; r < 3; ++r) {
            b[size_t(r)] += s.fa[i] * n[r] * np;
            for (int c = 0; c < 3; ++c) A[size_t(r * 3 + c)] += s.fa[i] * n[r] * n[c];
        }
    }
    double tr = A[0] + A[4] + A[8];
    std::vector<double> x;
    double val[3];
    {
        double C[3][3] = {{A[0], A[1], A[2]}, {A[3], A[4], A[5]}, {A[6], A[7], A[8]}};
        ON_3dVector v[3];
        eigen3(C, val, v);
    }
    if (val[0] < 1e-4 * tr || !solve(A, b, 3, x)) {
        f.invalidWhy = "the normals do not meet at an apex (it is a cylinder or flat)";
        return f;
    }
    ON_3dPoint apex(x[0], x[1], x[2]);
    double mh = 0, W = 0;
    for (size_t i = 0; i < s.p.size(); ++i) mh += s.w[i] * (a0 * (s.p[i] - apex)), W += s.w[i];
    if (mh < 0) a0 = -a0;
    double sinT = 0;
    for (size_t i = 0; i < s.fn.size(); ++i) sinT += s.fa[i] * std::abs(s.fn[i] * a0);
    sinT /= std::max(s.area, 1e-300);
    double theta = std::asin(std::clamp(sinT, 0.0, 0.999));
    ON_3dVector e1, e2;
    frameOf(a0, e1, e2);
    auto axisOf = [&](const std::vector<double>& q) {
        ON_3dVector a = a0 + q[3] * e1 + q[4] * e2;
        a.Unitize();
        return a;
    };
    auto resid = [&](const std::vector<double>& q, size_t i) {
        const ON_3dPoint o(q[0], q[1], q[2]);
        const ON_3dVector a = axisOf(q);
        const ON_3dVector d = s.p[i] - o;
        const double hh = d * a;
        const double rho = (d - hh * a).Length();
        return rho * std::cos(q[5]) - hh * std::sin(q[5]);
    };
    const double h = 1e-6 * std::max(size, 1e-9);
    std::vector<double> prm = levenberg({apex.x, apex.y, apex.z, 0, 0, theta}, resid, s, sampleIndices(s), {h, h, h, 1e-7, 1e-7, 1e-7});
    f.origin = ON_3dPoint(prm[0], prm[1], prm[2]);
    f.axis = axisOf(prm);
    f.halfAngle = std::abs(prm[5]) / kDeg;
    extentAlong(f, s);
    const double t = std::tan(std::abs(prm[5]));
    f.radius = std::max(0.0, f.from) * t;
    f.radius2 = std::max(0.0, f.to) * t;
    f.centre = f.origin + 0.5 * (f.from + f.to) * f.axis;
    f.scale = std::max(0.5 * (f.radius + f.radius2), 1e-9);
    errorsOf(f, s, [&](const ON_3dPoint& p) {
        const ON_3dVector d = p - f.origin;
        const double hh = d * f.axis;
        return (d - hh * f.axis).Length() * std::cos(std::abs(prm[5])) - hh * std::sin(std::abs(prm[5]));
    });
    f.valid = true;
    if (f.halfAngle < 1.5) f.valid = false, f.invalidWhy = "its half angle would be under 1.5 degrees (it is a cylinder)";
    else if (f.halfAngle > 85) f.valid = false, f.invalidWhy = "its half angle would be over 85 degrees (it is nearly flat)";
    else if (f.from < -1e-6 * size) f.valid = false, f.invalidWhy = "the region would run past the apex";
    return f;
}

int simplicity(FitShape s) { return s == FitShape::Plane ? 0 : s == FitShape::Sphere ? 1 : s == FitShape::Cylinder ? 2 : 3; }

// Face neighbours across edges (by the mesh's topology: vertices at one place are one).
std::vector<std::vector<int>> faceNeighbours(const ON_Mesh& m)
{
    std::vector<std::vector<int>> nb(size_t(m.FaceCount()));
    const ON_MeshTopology& top = m.Topology();
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& te = top.m_tope[e];
        for (int i = 0; i < te.m_topf_count; ++i)
            for (int j = i + 1; j < te.m_topf_count; ++j) {
                nb[size_t(te.m_topfi[i])].push_back(te.m_topfi[j]);
                nb[size_t(te.m_topfi[j])].push_back(te.m_topfi[i]);
            }
    }
    return nb;
}

// Face normals averaged with their neighbours' (twice), so noise does not cut a smooth region up.
std::vector<ON_3dVector> smoothedNormals(const ON_Mesh& m, const std::vector<std::vector<int>>& nb)
{
    const int n = m.FaceCount();
    std::vector<ON_3dVector> nn(static_cast<size_t>(n), ON_3dVector::ZeroVector);
    std::vector<double> area(static_cast<size_t>(n), 0.0);
    for (int f = 0; f < n; ++f) nn[size_t(f)] = faceNormalArea(m, f, &area[size_t(f)]);
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<ON_3dVector> next(static_cast<size_t>(n), ON_3dVector::ZeroVector);
        for (int f = 0; f < n; ++f) {
            ON_3dVector s = 2 * area[size_t(f)] * nn[size_t(f)];
            for (int g : nb[size_t(f)])
                if (nn[size_t(g)] * nn[size_t(f)] > 0.5) s += area[size_t(g)] * nn[size_t(g)];  // not across sharp creases
            s.Unitize();
            next[size_t(f)] = s;
        }
        nn = std::move(next);
    }
    return nn;
}

std::vector<int> grow(int seed, const std::vector<std::vector<int>>& nb, const std::vector<ON_3dVector>& nn, double cosMax,
                      std::vector<char>& taken)
{
    std::vector<int> out;
    std::deque<int> todo{seed};
    taken[size_t(seed)] = 1;
    while (!todo.empty()) {
        const int f = todo.front();
        todo.pop_front();
        out.push_back(f);
        for (int g : nb[size_t(f)])
            if (!taken[size_t(g)] && nn[size_t(f)] * nn[size_t(g)] >= cosMax) {
                taken[size_t(g)] = 1;
                todo.push_back(g);
            }
    }
    return out;
}

}  // namespace

const char* fitShapeName(FitShape s)
{
    switch (s) {
    case FitShape::Plane: return "plane";
    case FitShape::Sphere: return "sphere";
    case FitShape::Cylinder: return "cylinder";
    case FitShape::Cone: return "cone";
    }
    return "?";
}

std::optional<FitShape> fitShapeNamed(const std::string& name)
{
    std::string l;
    for (char c : name) l += char(std::tolower(static_cast<unsigned char>(c)));
    if (l.empty()) return std::nullopt;
    for (FitShape s : {FitShape::Plane, FitShape::Sphere, FitShape::Cylinder, FitShape::Cone})
        if (std::string(fitShapeName(s)).rfind(l, 0) == 0) return s;
    return std::nullopt;
}

const char* fitQuality(const ShapeFit& f)
{
    if (!f.valid) return "poor";
    const double r = f.relError();
    return r <= 0.015 ? "good" : r <= 0.05 ? "rough" : "poor";
}

std::vector<int> meshFacesNear(const ON_Mesh& mesh, const ON_3dPoint& at, double radius)
{
    std::vector<int> out;
    for (int f = 0; f < mesh.FaceCount(); ++f)
        if (faceCentre(mesh, f).DistanceTo(at) <= radius) out.push_back(f);
    return out;
}

std::vector<int> meshFacesInBox(const ON_Mesh& mesh, const ON_BoundingBox& box)
{
    std::vector<int> out;
    for (int f = 0; f < mesh.FaceCount(); ++f)
        if (box.IsPointIn(faceCentre(mesh, f))) out.push_back(f);
    return out;
}

std::vector<int> meshFacesFacing(const ON_Mesh& mesh, const ON_3dVector& dir, double maxDegrees)
{
    ON_3dVector d = dir;
    if (!d.Unitize()) return {};
    const double c = std::cos(maxDegrees * kDeg);
    std::vector<int> out;
    for (int f = 0; f < mesh.FaceCount(); ++f)
        if (faceNormalArea(mesh, f) * d >= c) out.push_back(f);
    return out;
}

std::vector<int> meshGrowRegion(const ON_Mesh& mesh, const ON_3dPoint& seed, double angleDegrees)
{
    if (mesh.FaceCount() == 0) return {};
    int best = 0;
    double bd = 1e300;
    for (int f = 0; f < mesh.FaceCount(); ++f)
        if (const double d = faceCentre(mesh, f).DistanceTo(seed); d < bd) bd = d, best = f;
    const auto nb = faceNeighbours(mesh);
    const auto nn = smoothedNormals(mesh, nb);
    std::vector<char> taken(size_t(mesh.FaceCount()), 0);
    return grow(best, nb, nn, std::cos(angleDegrees * kDeg), taken);
}

double meshFacesArea(const ON_Mesh& mesh, const std::vector<int>& faces)
{
    double a = 0;
    for (int f : faces) {
        double fa = 0;
        faceNormalArea(mesh, f, &fa);
        a += fa;
    }
    return a;
}

std::vector<std::vector<int>> meshSmoothRegions(const ON_Mesh& mesh, double angleDegrees)
{
    const auto nb = faceNeighbours(mesh);
    const auto nn = smoothedNormals(mesh, nb);
    std::vector<char> taken(size_t(mesh.FaceCount()), 0);
    std::vector<std::vector<int>> out;
    const double c = std::cos(angleDegrees * kDeg);
    for (int f = 0; f < mesh.FaceCount(); ++f)
        if (!taken[size_t(f)]) out.push_back(grow(f, nb, nn, c, taken));
    std::vector<double> area;
    for (const auto& r : out) area.push_back(meshFacesArea(mesh, r));
    std::vector<size_t> order(out.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return area[a] > area[b]; });
    std::vector<std::vector<int>> sorted;
    for (size_t i : order) sorted.push_back(std::move(out[i]));
    return sorted;
}

ShapeFit fitMeshRegion(const ON_Mesh& mesh, const std::vector<int>& faces, FitShape shape)
{
    const Samples s = samplesOf(mesh, faces);
    if (s.p.size() < 4 || s.area <= 0) {
        ShapeFit f;
        f.shape = shape;
        f.invalidWhy = "the region has too few faces";
        return f;
    }
    switch (shape) {
    case FitShape::Plane: return fitPlane(s);
    case FitShape::Sphere: return fitSphere(s);
    case FitShape::Cylinder: return fitCylinder(s);
    case FitShape::Cone: return fitCone(s);
    }
    return {};
}

std::vector<ShapeFit> fitMeshRegionAll(const ON_Mesh& mesh, const std::vector<int>& faces)
{
    std::vector<ShapeFit> all;
    for (FitShape s : {FitShape::Plane, FitShape::Sphere, FitShape::Cylinder, FitShape::Cone}) all.push_back(fitMeshRegion(mesh, faces, s));
    double best = 1e300;
    for (const ShapeFit& f : all)
        if (f.valid) best = std::min(best, f.rmsError);
    const double size = samplesOf(mesh, faces).box.Diagonal().Length();
    std::stable_sort(all.begin(), all.end(), [&](const ShapeFit& a, const ShapeFit& b) {
        if (a.valid != b.valid) return a.valid;
        if (!a.valid) return false;
        // Within 30% of the best error (or both tiny), the simpler shape first.
        const double near = 1.3 * best + 1e-6 * size;
        const bool an = a.rmsError <= near, bn = b.rmsError <= near;
        if (an != bn) return an;
        if (an) return simplicity(a.shape) < simplicity(b.shape);
        return a.rmsError < b.rmsError;
    });
    return all;
}

std::unique_ptr<ON_Brep> brepOfFit(const ShapeFit& f)
{
    if (!f.valid) return nullptr;
    std::unique_ptr<ON_Brep> b;
    switch (f.shape) {
    case FitShape::Plane: {
        if (f.outline.size() < 3) return nullptr;
        ON_Polyline pl;
        for (const ON_3dPoint& p : f.outline) pl.Append(p);
        pl.Append(f.outline.front());
        ON_PolylineCurve crv(pl);
        ON_Plane plane(f.origin, f.axis);
        b.reset(ON_BrepTrimmedPlane(plane, crv));
        break;
    }
    case FitShape::Sphere: b.reset(ON_BrepSphere(ON_Sphere(f.origin, f.radius))); break;
    case FitShape::Cylinder: {
        ON_Circle c(ON_Plane(f.origin, f.axis), f.radius);
        ON_Cylinder cyl(c, f.to - f.from);
        b.reset(ON_BrepCylinder(cyl, true, true));
        break;
    }
    case FitShape::Cone: {
        ON_3dVector x;
        x.PerpendicularTo(f.axis);
        x.Unitize();
        const ON_3dPoint p0 = f.origin + f.from * f.axis + f.radius * x, p1 = f.origin + f.to * f.axis + f.radius2 * x;
        auto* rev = new ON_RevSurface();
        rev->m_curve = new ON_LineCurve(p0, p1);
        rev->m_axis = ON_Line(f.origin, f.origin + f.axis);
        rev->m_angle.Set(0, 2 * ON_PI);
        rev->m_t = rev->m_angle;
        ON_RevSurface* rs = rev;
        b.reset(ON_BrepRevSurface(rs, f.radius > 0, true));
        if (!b) delete rs;
        break;
    }
    }
    if (b && !b->IsValid()) b.reset();
    return b;
}

std::string fitText(const ShapeFit& f)
{
    std::string t = std::string(fitShapeName(f.shape)) + ": ";
    if (!f.valid) return t + "no fit (" + f.invalidWhy + ")";
    switch (f.shape) {
    case FitShape::Plane: {
        t += "through " + pt(f.origin) + ", normal " + vec(f.axis);
        double lo1 = 1e300, hi1 = -1e300, lo2 = 1e300, hi2 = -1e300;
        const ON_Plane pl(f.origin, f.axis);
        for (const ON_3dPoint& p : f.outline) {
            double u = 0, v = 0;
            pl.ClosestPointTo(p, &u, &v);
            lo1 = std::min(lo1, u), hi1 = std::max(hi1, u), lo2 = std::min(lo2, v), hi2 = std::max(hi2, v);
        }
        if (!f.outline.empty()) t += ", outline about " + num(hi1 - lo1) + " x " + num(hi2 - lo2);
        break;
    }
    case FitShape::Sphere: t += "centre " + pt(f.origin) + ", radius " + num(f.radius); break;
    case FitShape::Cylinder:
        t += "axis from " + pt(f.origin) + " along " + vec(f.axis) + ", radius " + num(f.radius) + ", length " + num(f.to - f.from) +
             " (to " + pt(f.origin + (f.to - f.from) * f.axis) + "), centre " + pt(f.centre);
        break;
    case FitShape::Cone:
        t += "apex " + pt(f.origin) + ", axis " + vec(f.axis) + ", half angle " + num(f.halfAngle) + " degrees, radius " + num(f.radius) +
             " at " + num(f.from) + " to " + num(f.radius2) + " at " + num(f.to) + " from the apex";
        break;
    }
    char b[200];
    std::snprintf(b, sizeof b, "; mean error %s, max %s (rms %.2g%% of its %s): %s", num(f.meanError).c_str(), num(f.maxError).c_str(),
                  100 * f.relError(), f.shape == FitShape::Plane ? "size" : "radius", fitQuality(f));
    return t + b;
}

AlignResult alignTransform(const ON_BoundingBox& box, const AlignRequest& req, double cplaneZ,
                           const std::function<ON_BoundingBox(const ON_Xform&)>& boxAfter)
{
    AlignResult r;
    r.before = box;
    std::string up;
    for (char c : req.up) up += char(std::tolower(static_cast<unsigned char>(c)));
    if (!up.empty() && up[0] != '+' && up[0] != '-') up = "+" + up;
    ON_3dVector from;
    if (up == "+x") from = ON_3dVector(1, 0, 0);
    else if (up == "-x") from = ON_3dVector(-1, 0, 0);
    else if (up == "+y") from = ON_3dVector(0, 1, 0);
    else if (up == "-y") from = ON_3dVector(0, -1, 0);
    else if (up == "+z") from = ON_3dVector(0, 0, 1);
    else if (up == "-z") from = ON_3dVector(0, 0, -1);
    else {
        r.error = "Up is +x, -x, +y, -y, +z or -z (the object's direction that points up now), not " + req.up + ".";
        return r;
    }
    ON_Xform rot = ON_Xform::IdentityTransformation;
    const ON_3dPoint c = box.Center();
    if (up == "+z") r.turned = "none (+z is up already)";
    else if (up == "-z") {
        rot.Rotation(ON_PI, ON_3dVector(1, 0, 0), c);
        r.turned = "-z up to +z: 180 degrees about x";
    } else {
        const ON_3dVector ax = ON_CrossProduct(from, ON_3dVector(0, 0, 1));
        rot.Rotation(from, ON_3dVector(0, 0, 1), c);
        char b[120];
        const char* axisName = std::abs(ax.x) > 0.5 ? "x" : "y";
        const double sign = std::abs(ax.x) > 0.5 ? ax.x : ax.y;
        std::snprintf(b, sizeof b, "%s up to +z: %s90 degrees about %s", up.c_str(), sign < 0 ? "-" : "", axisName);
        r.turned = b;
    }
    ON_BoundingBox rb = boxAfter(rot);
    if (!rb.IsValid()) {
        r.error = "The objects have no size.";
        return r;
    }
    const ON_3dVector d = rb.Diagonal();
    if (!req.sizeAlong.empty()) {
        double now = 0;
        if (req.sizeAlong == "height") now = d.z;
        else if (req.sizeAlong == "length") now = d.x;
        else if (req.sizeAlong == "width") now = d.y;
        else if (req.sizeAlong == "longest") now = std::max({d.x, d.y, d.z});
        if (now <= 0 || req.size <= 0) {
            r.error = "Cannot scale: the " + req.sizeAlong + " is 0 or the size given is not above 0.";
            return r;
        }
        r.scale = req.size / now;
    }
    const ON_3dPoint rc = rb.Center();
    const ON_Xform sc = ON_Xform::ScaleTransformation(rc, r.scale);
    // After scaling about its centre: box half sizes scale, centre stays.
    ON_3dVector move(0, 0, 0);
    if (req.centre) move.x = req.centre->x - rc.x, move.y = req.centre->y - rc.y;
    if (req.base) move.z = cplaneZ - (rc.z - 0.5 * d.z * r.scale);
    else if (req.centre) move.z = req.centre->z - rc.z;
    r.moved = move;
    r.xf = ON_Xform::TranslationTransformation(move) * sc * rot;
    r.after = boxAfter(r.xf);
    return r;
}

}  // namespace dn
