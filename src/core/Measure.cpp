// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Measure.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <thread>
#include <vector>

namespace dn {

namespace {

constexpr double kPi = 3.14159265358979323846;

struct Gauss {
    std::vector<double> x, w;
    explicit Gauss(int n) : x(size_t(n)), w(size_t(n))
    {
        // Roots of the Legendre polynomial, by Newton from the usual first guess.
        for (int i = 0; i < n; ++i) {
            double r = std::cos(kPi * (i + 0.75) / (n + 0.5)), d = 1;
            for (int it = 0; it < 100; ++it) {
                double p0 = 1, p1 = r;
                for (int k = 2; k <= n; ++k) {
                    const double p2 = ((2 * k - 1) * r * p1 - (k - 1) * p0) / k;
                    p0 = p1;
                    p1 = p2;
                }
                d = n * (r * p1 - p0) / (r * r - 1);
                const double step = p1 / d;
                r -= step;
                if (std::abs(step) < 1e-16) break;
            }
            x[size_t(i)] = r;
            w[size_t(i)] = 2 / ((1 - r * r) * d * d);
        }
    }
};

const Gauss& coarseRule()
{
    static const Gauss g(8);
    return g;
}
// Card 77L: for brepAreaQuick, on faces of very many spans.
const Gauss& quickCoarseRule()
{
    static const Gauss g(2);
    return g;
}
const Gauss& quickRule()
{
    static const Gauss g(3);
    return g;
}
// Card 77N: tried first on every face: a quarter of the work, kept only where the two agree a hundred times better than
// asked (most faces of a body of many small ones do).
const Gauss& firstCoarseRule()
{
    static const Gauss g(4);
    return g;
}
const Gauss& firstRule()
{
    static const Gauss g(6);
    return g;
}
const Gauss& fineRule()
{
    static const Gauss g(12);
    return g;
}

const int kMaxLevel = 5;                  // pieces halved at most this many times
const long long kEvaluations = 6000000;  // per face: stop refining a face past this much work

std::vector<double> knotsOf(const ON_Surface& s, int dir)
{
    const int spans = s.SpanCount(dir);
    std::vector<double> k(size_t(std::max(spans, 0) + 1));
    if (spans <= 0 || !s.GetSpanVector(dir, k.data())) {
        const ON_Interval d = s.Domain(dir);
        return {d.Min(), d.Max()};
    }
    return k;
}

// One stretch of a trim curve, within one knot span of the surface.
struct Piece {
    const ON_BrepTrim* trim;
    double a, b;
};

// Where the trim's u (dir 0) or v (dir 1) crosses `knot` between ta and tb.
double crossing(const ON_BrepTrim& trim, int dir, double knot, double ta, double tb)
{
    const double fa = trim.PointAt(ta)[dir] - knot;
    for (int i = 0; i < 48; ++i) {
        const double m = 0.5 * (ta + tb), fm = trim.PointAt(m)[dir] - knot;
        if ((fa < 0) == (fm < 0)) ta = m;
        else tb = m;
    }
    return 0.5 * (ta + tb);
}

std::vector<double> trimSamples(const ON_BrepTrim& trim)
{
    const int spans = trim.SpanCount();
    std::vector<double> k(size_t(std::max(spans, 0) + 1)), out;
    const ON_Interval d = trim.Domain();
    if (spans <= 0 || !trim.GetSpanVector(k.data())) k = {d.Min(), d.Max()};
    out.push_back(k[0]);
    for (size_t s = 0; s + 1 < k.size(); ++s) {
        // Card 77N: a stretch that is straight and evenly run in (u, v) (an untrimmed surface's borders, most faces of a
        // chain, a solid of revolution ...) is one smooth piece: cut in eight it cost eight times the work for nothing.
        double at[9];
        ON_3dPoint q[9];
        for (int i = 0; i <= 8; ++i) at[i] = k[s] + (k[s + 1] - k[s]) * i / 8, q[i] = trim.PointAt(at[i]);
        const ON_3dVector along = q[8] - q[0];
        const double off = 1e-9 * (std::abs(along.x) + std::abs(along.y));
        bool even = true;
        for (int i = 1; i < 8 && even; ++i) {
            const ON_3dVector d = q[i] - (q[0] + along * (i / 8.0));
            even = std::abs(d.x) <= off && std::abs(d.y) <= off;
        }
        if (even) out.push_back(at[8]);
        else
            for (int i = 1; i <= 8; ++i) out.push_back(at[i]);
    }
    return out;
}

std::vector<Piece> piecesOf(const ON_BrepFace& face, const std::vector<double> knots[2])
{
    std::vector<Piece> out;
    const ON_Interval du = face.Domain(0), dv = face.Domain(1);
    const double eps[2] = {1e-12 * du.Length(), 1e-12 * dv.Length()};
    for (int li = 0; li < face.LoopCount(); ++li) {
        const ON_BrepLoop* loop = face.Loop(li);
        if (!loop || loop->m_type == ON_BrepLoop::ptonsrf) continue;
        for (int ti = 0; ti < loop->TrimCount(); ++ti) {
            const ON_BrepTrim* trim = loop->Trim(ti);
            if (!trim || !trim->TrimCurveOf()) continue;
            const std::vector<double> ts = trimSamples(*trim);
            std::vector<double> cuts = ts;
            for (size_t i = 1; i < ts.size(); ++i) {
                const ON_3dPoint p = trim->PointAt(ts[i - 1]), q = trim->PointAt(ts[i]);
                for (int dir = 0; dir < 2; ++dir) {
                    const double lo = std::min(p[dir], q[dir]) + eps[dir], hi = std::max(p[dir], q[dir]) - eps[dir];
                    auto it = std::upper_bound(knots[dir].begin(), knots[dir].end(), lo);
                    for (; it != knots[dir].end() && *it < hi; ++it)
                        cuts.push_back(crossing(*trim, dir, *it, ts[i - 1], ts[i]));
                }
            }
            std::sort(cuts.begin(), cuts.end());
            const double small = 1e-13 * trim->Domain().Length();
            for (size_t i = 1; i < cuts.size(); ++i)
                if (cuts[i] - cuts[i - 1] > small) out.push_back({trim, cuts[i - 1], cuts[i]});
        }
    }
    return out;
}

template <size_t N> using Vals = std::array<double, N>;

template <size_t N> void addScaled(Vals<N>& to, const Vals<N>& v, double k)
{
    for (size_t i = 0; i < N; ++i) to[i] += k * v[i];
}

// The integral of integrand(point, Su x Sv) (N values at once) over the face's trimmed domain, as the integral along
// its trims of F(u, v) dv, where F is the integral of the integrand across u from the domain's start.
template <size_t N, class F>
Vals<N> overFace(const ON_BrepFace& face, const std::vector<Piece>& pieces, const std::vector<double>& uKnots, const Gauss& g,
                 int level, long long& work, F integrand)
{
    const int parts = 1 << level;
    const ON_Interval du = face.Domain(0), dv = face.Domain(1);
    const double u0 = du.Min();
    const double vTiny = 1e-14 * dv.Length();
    int hint[2] = {0, 0};
    const size_t n = g.x.size();

    auto across = [&](double u, double v) {
        Vals<N> sum{};
        for (size_t s = 0; s + 1 < uKnots.size() && uKnots[s] < u; ++s) {
            const double a = uKnots[s], b = std::min(uKnots[s + 1], u);
            const double step = (b - a) / parts;
            for (int p = 0; p < parts; ++p) {
                const double h = 0.5 * step, m = a + (p + 0.5) * step;
                for (size_t k = 0; k < n; ++k) {
                    ON_3dPoint P;
                    ON_3dVector Su, Sv;
                    if (!face.Ev1Der(m + h * g.x[k], v, P, Su, Sv, 0, hint)) continue;
                    addScaled<N>(sum, integrand(P, ON_CrossProduct(Su, Sv)), g.w[k] * h);
                    ++work;
                }
            }
        }
        return sum;
    };

    Vals<N> total{};
    for (const Piece& piece : pieces) {
        const double step = (piece.b - piece.a) / parts;
        for (int p = 0; p < parts; ++p) {
            const double h = 0.5 * step, m = piece.a + (p + 0.5) * step;
            for (size_t k = 0; k < n; ++k) {
                ON_3dPoint q;
                ON_3dVector d;
                if (!piece.trim->Ev1Der(m + h * g.x[k], q, d)) continue;
                if (std::abs(d.y) * std::abs(h) < vTiny) continue;  // running along u: adds nothing
                const double u = std::clamp(q.x, du.Min(), du.Max());
                if (u <= u0) continue;  // F is zero at the domain's start
                addScaled<N>(total, across(u, std::clamp(q.y, dv.Min(), dv.Max())), g.w[k] * h * d.y);
            }
        }
    }
    return total;
}

template <size_t N> struct MeasuredN {
    Vals<N> value{}, error{};
};

// Each face integrated until every value is within its tolerance (or the work runs out). signByFirst: each face's
// values turned to make the first one positive (an area: the trims' direction gives the sign).
template <size_t N, class MakeIntegrand>
MeasuredN<N> overBrep(const ON_Brep& b, const Vals<N>& tolerance, MakeIntegrand makeIntegrand, bool signByFirst, long long budget = kEvaluations)
{
    const int nf = b.m_F.Count();
    std::vector<MeasuredN<N>> each(size_t(std::max(nf, 0)));
    std::vector<size_t> cost(each.size(), 0);
    auto measure = [&](int fi) {
        const ON_BrepFace& face = b.m_F[fi];
        const std::vector<double> knots[2] = {knotsOf(face, 0), knotsOf(face, 1)};
        const std::vector<Piece> pieces = piecesOf(face, knots);
        const auto integrand = makeIntegrand(face);
        long long work = 0;
        Vals<N> value{}, error{};
        // Within a budget the first level alone may go far past it (a groove's floor: thousands of trim pieces, each
        // integrated across hundreds of spans): low rules there, whose many short pieces still give several figures.
        const size_t nc = coarseRule().x.size(), nfine = fineRule().x.size();
        const bool light = budget < kEvaluations && (long long)(pieces.size() * knots[0].size() / 2 * (nc * nc + nfine * nfine)) > budget;
        const Gauss &low = light ? quickCoarseRule() : coarseRule(), &high = light ? quickRule() : fineRule();
        auto tryRules = [&](const Gauss& a, const Gauss& b, int level, double share) {
            const Vals<N> coarse = overFace<N>(face, pieces, knots[0], a, level, work, integrand);
            value = overFace<N>(face, pieces, knots[0], b, level, work, integrand);
            bool within = true;
            for (size_t i = 0; i < N; ++i) {
                error[i] = std::abs(value[i] - coarse[i]);
                if (!(error[i] <= share * tolerance[i])) within = false;
            }
            return within;
        };
        // Card 77N: the cheap pass (kept where it agrees a hundred times better than asked); on a light face between its
        // lowest rules and their halving, where it is within the budget.
        const size_t n0 = firstCoarseRule().x.size(), n1 = firstRule().x.size();
        const bool afford = (long long)(pieces.size() * knots[0].size() / 2 * (n0 * n0 + n1 * n1)) <= budget;
        bool within = !light && tryRules(firstCoarseRule(), firstRule(), 0, budget < kEvaluations ? 1 : 0.01);
        for (int level = 0; level <= kMaxLevel && !within; ++level) {
            within = tryRules(low, high, level, 1);
            if (!within && light && level == 0 && afford) within = tryRules(firstCoarseRule(), firstRule(), 0, 1);
            if (work > budget) break;
        }
        const double sign = signByFirst && value[0] < 0 ? -1 : 1;
        for (size_t i = 0; i < N; ++i) each[size_t(fi)].value[i] = sign * value[i];
        each[size_t(fi)].error = error;
    };
    // Card 77N: the faces at once on every core when there is much to do (a chain of 259 links took half a minute); each
    // face is measured alone and the sums are taken in the faces' order, so the figures are the same either way.
    size_t spans = 0;
    for (int fi = 0; fi < nf; ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        size_t trims = 0;
        for (int li = 0; li < f.LoopCount(); ++li) trims += f.Loop(li) ? size_t(f.Loop(li)->TrimCount()) : 0;
        cost[size_t(fi)] = size_t(std::max(1, f.SpanCount(0))) * (size_t(std::max(1, f.SpanCount(1))) + trims);
        spans += cost[size_t(fi)];
    }
    const int threads = nf > 1 && spans > 500 ? std::min(nf, int(std::max(1u, std::thread::hardware_concurrency()))) : 1;
    if (threads <= 1) {
        for (int fi = 0; fi < nf; ++fi) measure(fi);
    } else {
        std::vector<int> order(each.size());
        for (int fi = 0; fi < nf; ++fi) order[size_t(fi)] = fi;
        std::stable_sort(order.begin(), order.end(), [&](int x, int y) { return cost[size_t(x)] > cost[size_t(y)]; });  // the heaviest first
        coarseRule(), fineRule(), quickCoarseRule(), quickRule(), firstCoarseRule(), firstRule();
        std::atomic<size_t> next{0};
        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t)
            pool.emplace_back([&] {
                for (size_t i; (i = next.fetch_add(1)) < order.size();) measure(order[i]);
            });
        for (std::thread& t : pool) t.join();
    }
    MeasuredN<N> out;
    for (const MeasuredN<N>& m : each)
        for (size_t i = 0; i < N; ++i) out.value[i] += m.value[i], out.error[i] += m.error[i];
    return out;
}

double diagonalOf(const ON_Geometry& g)
{
    const ON_BoundingBox box = g.BoundingBox();
    return box.IsValid() ? box.Diagonal().Length() : 0;
}

ON_3dPoint meshPoint(const ON_Mesh& m, int i)
{
    return m.HasDoublePrecisionVertices() ? m.m_dV[i] : ON_3dPoint(m.m_V[i]);
}

// Each triangle of the mesh's faces.
template <class F> void forTriangles(const ON_Mesh& m, F f)
{
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& face = m.m_F[i];
        f(meshPoint(m, face.vi[0]), meshPoint(m, face.vi[1]), meshPoint(m, face.vi[2]));
        if (face.IsQuad()) f(meshPoint(m, face.vi[0]), meshPoint(m, face.vi[2]), meshPoint(m, face.vi[3]));
    }
}

}  // namespace

Measured brepArea(const ON_Brep& b)
{
    const double d = diagonalOf(b);
    auto make = [](const ON_BrepFace&) { return [](const ON_3dPoint&, const ON_3dVector& n) { return Vals<1>{n.Length()}; }; };
    const MeasuredN<1> m = overBrep<1>(b, {1e-9 * d * d}, make, true);
    return {m.value[0], m.error[0]};
}

double brepAreaQuick(const ON_Brep& b)
{
    const double d = diagonalOf(b);
    auto make = [](const ON_BrepFace&) { return [](const ON_3dPoint&, const ON_3dVector& n) { return Vals<1>{n.Length()}; }; };
    return overBrep<1>(b, {1e-6 * d * d}, make, true, 100000).value[0];
}

Measured brepVolume(const ON_Brep& b) { return brepVolume(b, 1e-9); }

Measured brepVolume(const ON_Brep& b, double relative)
{
    const double d = diagonalOf(b);
    const ON_3dPoint c = b.BoundingBox().Center();
    auto make = [c](const ON_BrepFace& face) {
        const double sign = face.m_bRev ? -1 : 1;
        return [c, sign](const ON_3dPoint& p, const ON_3dVector& n) { return Vals<1>{sign * ((p - c) * n) / 3}; };
    };
    const MeasuredN<1> m = overBrep<1>(b, {relative * d * d * d}, make, false);
    return {std::abs(m.value[0]), m.error[0]};
}

bool enclosedArea(const ON_Curve& c, double tolerance, Measured& out)
{
    ON_Plane plane;
    if (!c.IsClosed() || !c.IsPlanar(&plane, tolerance)) return false;
    const int spans = c.SpanCount();
    std::vector<double> k(size_t(std::max(spans, 0) + 1));
    if (spans <= 0 || !c.GetSpanVector(k.data())) k = {c.Domain().Min(), c.Domain().Max()};
    const ON_3dPoint o = c.PointAtStart();
    auto integrate = [&](const Gauss& g) {
        double sum = 0;
        for (size_t s = 0; s + 1 < k.size(); ++s) {
            const double step = (k[s + 1] - k[s]) / 16;
            for (int p = 0; p < 16; ++p) {
                const double h = 0.5 * step, m = k[s] + (p + 0.5) * step;
                for (size_t i = 0; i < g.x.size(); ++i) {
                    ON_3dPoint q;
                    ON_3dVector d;
                    if (!c.Ev1Der(m + h * g.x[i], q, d)) continue;
                    sum += g.w[i] * h * (ON_CrossProduct(q - o, d) * plane.zaxis);
                }
            }
        }
        return 0.5 * sum;
    };
    const double fine = integrate(fineRule());
    out.value = std::abs(fine);
    out.error = std::abs(fine - integrate(coarseRule()));
    return true;
}

double meshArea(const ON_Mesh& m)
{
    double area = 0;
    forTriangles(m, [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) {
        area += 0.5 * ON_CrossProduct(b - a, c - a).Length();
    });
    return area;
}

double meshVolume(const ON_Mesh& m)
{
    const ON_3dPoint o = m.BoundingBox().Center();
    double v = 0;
    forTriangles(m, [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) {
        v += ON_CrossProduct(a - o, b - o) * (c - o) / 6;
    });
    return std::abs(v);
}

// ---------------------------------------------------------------- moments

namespace {

// From moments taken about `c` (rel: size, the three first moments, then xx, yy, zz, xy, yz, zx) to moments about the
// world origin, the errors carried along.
MassProperties aboutOrigin(const Vals<10>& rel, const Vals<10>& err, const ON_3dPoint& c)
{
    MassProperties m;
    const double M = rel[0];
    const double f[3] = {rel[1], rel[2], rel[3]};
    const double S[3][3] = {{rel[4], rel[7], rel[9]}, {rel[7], rel[5], rel[8]}, {rel[9], rel[8], rel[6]}};
    const double cc[3] = {c.x, c.y, c.z};
    m.size = M;
    m.sizeError = err[0];
    m.first = ON_3dVector(f[0] + M * cc[0], f[1] + M * cc[1], f[2] + M * cc[2]);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m.second[i][j] = S[i][j] + cc[i] * f[j] + f[i] * cc[j] + M * cc[i] * cc[j];
    const double cmax = std::max({std::abs(cc[0]), std::abs(cc[1]), std::abs(cc[2])});
    const double fe = std::max({err[1], err[2], err[3]});
    double se = 0;
    for (int i = 4; i < 10; ++i) se = std::max(se, err[size_t(i)]);
    m.firstError = fe + cmax * err[0];
    m.secondError = se + 2 * cmax * fe + cmax * cmax * err[0];
    return m;
}

// x p p^T into rel[4..9] (xx, yy, zz, xy, yz, zx).
void addOuter(Vals<10>& rel, const ON_3dVector& p, double k)
{
    rel[4] += k * p.x * p.x;
    rel[5] += k * p.y * p.y;
    rel[6] += k * p.z * p.z;
    rel[7] += k * p.x * p.y;
    rel[8] += k * p.y * p.z;
    rel[9] += k * p.z * p.x;
}

Vals<10> tolerances(double d, int power)
{
    Vals<10> t{};
    t[0] = 1e-9 * std::pow(d, power);
    for (int i = 1; i < 4; ++i) t[size_t(i)] = 1e-9 * std::pow(d, power + 1);
    for (int i = 4; i < 10; ++i) t[size_t(i)] = 1e-9 * std::pow(d, power + 2);
    return t;
}

// Eigenvalues and eigenvectors of a symmetric 3 x 3 matrix (Jacobi rotations).
void symmetricEigen(double a[3][3], double values[3], ON_3dVector vectors[3])
{
    double v[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int sweep = 0; sweep < 50; ++sweep) {
        const double off = std::abs(a[0][1]) + std::abs(a[0][2]) + std::abs(a[1][2]);
        const double scale = std::abs(a[0][0]) + std::abs(a[1][1]) + std::abs(a[2][2]);
        if (off <= 1e-15 * std::max(scale, 1e-300)) break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                if (std::abs(a[p][q]) <= 1e-300) continue;
                const double theta = (a[q][q] - a[p][p]) / (2 * a[p][q]);
                const double t = (theta >= 0 ? 1 : -1) / (std::abs(theta) + std::sqrt(theta * theta + 1));
                const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 3; ++k) {  // A = J^T A J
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
    std::sort(order, order + 3, [&](int i, int j) { return a[i][i] > a[j][j]; });
    for (int k = 0; k < 3; ++k) {
        values[k] = a[order[k]][order[k]];
        vectors[k] = ON_3dVector(v[0][order[k]], v[1][order[k]], v[2][order[k]]);
    }
}

}  // namespace

ON_3dPoint MassProperties::centroid() const
{
    return size != 0 ? ON_3dPoint(first.x / size, first.y / size, first.z / size) : ON_3dPoint::UnsetPoint;
}

double MassProperties::centroidError() const
{
    if (size == 0) return 0;
    const ON_3dPoint c = centroid();
    const double cmax = std::max({std::abs(c.x), std::abs(c.y), std::abs(c.z)});
    return (firstError + cmax * sizeError) / std::abs(size);
}

void MassProperties::add(const MassProperties& o)
{
    size += o.size;
    sizeError += o.sizeError;
    first += o.first;
    firstError += o.firstError;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) second[i][j] += o.second[i][j];
    secondError += o.secondError;
}

MassProperties brepAreaProperties(const ON_Brep& b)
{
    const double d = diagonalOf(b);
    const ON_3dPoint c = b.BoundingBox().Center();
    auto make = [c](const ON_BrepFace&) {
        return [c](const ON_3dPoint& p, const ON_3dVector& n) {
            const double a = n.Length();
            const ON_3dVector X = p - c;
            return Vals<10>{a, X.x * a, X.y * a, X.z * a, X.x * X.x * a, X.y * X.y * a, X.z * X.z * a, X.x * X.y * a, X.y * X.z * a, X.z * X.x * a};
        };
    };
    const MeasuredN<10> m = overBrep<10>(b, tolerances(d, 2), make, true);
    return aboutOrigin(m.value, m.error, c);
}

MassProperties brepVolumeProperties(const ON_Brep& b)
{
    const double d = diagonalOf(b);
    const ON_3dPoint c = b.BoundingBox().Center();
    // The divergence theorem: each integral over the volume as one over its boundary, of a field whose divergence it is.
    auto make = [c](const ON_BrepFace& face) {
        const double sign = face.m_bRev ? -1 : 1;
        return [c, sign](const ON_3dPoint& p, const ON_3dVector& n0) {
            const ON_3dVector n = sign * n0, X = p - c;
            const double x = X.x, y = X.y, z = X.z;
            return Vals<10>{(X * n) / 3,
                            x * x * n.x / 2, y * y * n.y / 2, z * z * n.z / 2,
                            x * x * x * n.x / 3, y * y * y * n.y / 3, z * z * z * n.z / 3,
                            x * x * y * n.x / 2, y * y * z * n.y / 2, z * z * x * n.z / 2};
        };
    };
    MeasuredN<10> m = overBrep<10>(b, tolerances(d, 3), make, false);
    if (m.value[0] < 0)  // faces pointing in
        for (double& v : m.value) v = -v;
    return aboutOrigin(m.value, m.error, c);
}

bool curveAreaProperties(const ON_Curve& c, double tolerance, MassProperties& out)
{
    ON_Plane plane;
    if (!c.IsClosed() || !c.IsPlanar(&plane, tolerance)) return false;
    plane.origin = c.PointAtStart();
    const int spans = c.SpanCount();
    std::vector<double> k(size_t(std::max(spans, 0) + 1));
    if (spans <= 0 || !c.GetSpanVector(k.data())) k = {c.Domain().Min(), c.Domain().Max()};
    // In the plane's (s, t): the integral of s^a t^b over the area is that of s^(a+1) t^b / (a+1) dt round the curve.
    auto integrate = [&](const Gauss& g) {
        Vals<6> sum{};  // 1, s, t, s^2, t^2, st
        for (size_t sp = 0; sp + 1 < k.size(); ++sp) {
            const double step = (k[sp + 1] - k[sp]) / 16;
            for (int p = 0; p < 16; ++p) {
                const double h = 0.5 * step, m = k[sp] + (p + 0.5) * step;
                for (size_t i = 0; i < g.x.size(); ++i) {
                    ON_3dPoint q;
                    ON_3dVector d;
                    if (!c.Ev1Der(m + h * g.x[i], q, d)) continue;
                    const ON_3dVector r = q - plane.origin;
                    const double s = r * plane.xaxis, t = r * plane.yaxis, dt = d * plane.yaxis;
                    const double w = g.w[i] * h * dt;
                    sum[0] += w * s;
                    sum[1] += w * s * s / 2;
                    sum[2] += w * s * t;
                    sum[3] += w * s * s * s / 3;
                    sum[4] += w * s * t * t;
                    sum[5] += w * s * s * t / 2;
                }
            }
        }
        return sum;
    };
    Vals<6> fine = integrate(fineRule());
    const Vals<6> coarse = integrate(coarseRule());
    const double sign = fine[0] < 0 ? -1 : 1;
    Vals<10> rel{}, err{};
    const ON_3dVector X = plane.xaxis, Y = plane.yaxis;
    auto put = [&](Vals<10>& to, const Vals<6>& v, double k) {
        to[0] = k * v[0];
        const ON_3dVector f = k * (v[1] * X + v[2] * Y);
        to[1] = f.x, to[2] = f.y, to[3] = f.z;
        // q q^T with q = sX + tY.
        const double ss = k * v[3], tt = k * v[4], st = k * v[5];
        auto e = [&](int i, int j) { return ss * X[i] * X[j] + tt * Y[i] * Y[j] + st * (X[i] * Y[j] + Y[i] * X[j]); };
        to[4] = e(0, 0), to[5] = e(1, 1), to[6] = e(2, 2), to[7] = e(0, 1), to[8] = e(1, 2), to[9] = e(2, 0);
    };
    put(rel, fine, sign);
    Vals<6> diff{};
    for (size_t i = 0; i < 6; ++i) diff[i] = std::abs(fine[i] - coarse[i]);
    put(err, diff, 1);
    for (double& e : err) e = std::abs(e);
    out = aboutOrigin(rel, err, plane.origin);
    return true;
}

MassProperties meshAreaProperties(const ON_Mesh& m)
{
    const ON_3dPoint o = m.BoundingBox().Center();
    Vals<10> rel{};
    forTriangles(m, [&](const ON_3dPoint& pa, const ON_3dPoint& pb, const ON_3dPoint& pc) {
        const ON_3dVector a = pa - o, b = pb - o, c = pc - o, s = a + b + c;
        const double A = 0.5 * ON_CrossProduct(b - a, c - a).Length();
        rel[0] += A;
        rel[1] += A * s.x / 3, rel[2] += A * s.y / 3, rel[3] += A * s.z / 3;
        // Over a triangle: the integral of p p^T is A/12 (a a^T + b b^T + c c^T + s s^T).
        for (const ON_3dVector& v : {a, b, c, s}) addOuter(rel, v, A / 12);
    });
    return aboutOrigin(rel, Vals<10>{}, o);
}

MassProperties meshVolumeProperties(const ON_Mesh& m)
{
    const ON_3dPoint o = m.BoundingBox().Center();
    Vals<10> rel{};
    // Tetrahedra from the centre to each triangle: the integral of p is V s / 4, of p p^T V/20 (sum v v^T + s s^T).
    forTriangles(m, [&](const ON_3dPoint& pa, const ON_3dPoint& pb, const ON_3dPoint& pc) {
        const ON_3dVector a = pa - o, b = pb - o, c = pc - o, s = a + b + c;
        const double V = ON_CrossProduct(a, b) * c / 6;
        rel[0] += V;
        rel[1] += V * s.x / 4, rel[2] += V * s.y / 4, rel[3] += V * s.z / 4;
        for (const ON_3dVector& v : {a, b, c, s}) addOuter(rel, v, V / 20);
    });
    if (rel[0] < 0)
        for (double& v : rel) v = -v;
    return aboutOrigin(rel, Vals<10>{}, o);
}

Inertia inertiaOf(const MassProperties& m)
{
    Inertia r;
    const auto& S = m.second;
    r.world[0] = S[1][1] + S[2][2];
    r.world[1] = S[2][2] + S[0][0];
    r.world[2] = S[0][0] + S[1][1];
    r.product[0] = S[0][1], r.product[1] = S[1][2], r.product[2] = S[2][0];
    const ON_3dPoint c = m.centroid();
    if (!c.IsValid()) return r;
    double C[3][3];
    const double cc[3] = {c.x, c.y, c.z};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) C[i][j] = S[i][j] - m.size * cc[i] * cc[j];
    r.centroid[0] = C[1][1] + C[2][2];
    r.centroid[1] = C[2][2] + C[0][0];
    r.centroid[2] = C[0][0] + C[1][1];
    for (int i = 0; i < 3; ++i) r.radii[i] = m.size > 0 && r.centroid[i] > 0 ? std::sqrt(r.centroid[i] / m.size) : 0;
    // The inertia tensor about the centroid: trace(C) I - C.
    const double tr = C[0][0] + C[1][1] + C[2][2];
    double J[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) J[i][j] = (i == j ? tr : 0) - C[i][j];
    symmetricEigen(J, r.principal, r.axes);
    return r;
}

}  // namespace dn
