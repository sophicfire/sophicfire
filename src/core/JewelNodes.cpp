// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-1: frames and sweeps, points on outlines, the placing modes. See core/JewelNodes.h.
#include "core/JewelNodes.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/CurveMath.h"
#include "core/SurfaceTools.h"

namespace dn::jewelnodes {

int namedIndex(const std::string& text, const std::vector<std::string>& names)
{
    std::string t;
    for (char c : text)
        if (!std::isspace(static_cast<unsigned char>(c)) && c != '-' && c != '_') t += char(std::tolower(static_cast<unsigned char>(c)));
    if (t.empty()) return -1;
    int found = -1, starts = 0;
    for (size_t i = 0; i < names.size(); ++i) {
        std::string n;
        for (char c : names[i])
            if (!std::isspace(static_cast<unsigned char>(c))) n += char(std::tolower(static_cast<unsigned char>(c)));
        if (n == t) return int(i);
        if (n.rfind(t, 0) == 0) found = int(i), ++starts;
    }
    return starts == 1 ? found : -1;
}

namespace {

ON_3dVector unitOr(ON_3dVector v, const ON_3dVector& fallback)
{
    return v.Unitize() ? v : fallback;
}

ON_3dVector squareTo(const ON_3dVector& t)
{
    ON_3dVector n;
    n.PerpendicularTo(t);
    n.Unitize();
    return n;
}

std::vector<double> clampedKnots(int order, int cvs)
{
    std::vector<double> k(size_t(order + cvs - 2));
    ON_MakeClampedUniformKnotVector(order, cvs, k.data(), 1.0);
    return k;
}

std::vector<double> periodicKnots(int order, int cvs)
{
    std::vector<double> k(size_t(order + cvs - 2));
    ON_MakePeriodicUniformKnotVector(order, cvs, k.data(), 1.0);
    return k;
}

}  // namespace

// ---------------------------------------------------------------- CurveFrames

CurveFrames::CurveFrames(const ON_Curve& c, const ON_3dVector* up, int samples)
{
    const double L = arcLength(c, c.Domain().Min(), c.Domain().Max());
    if (!(L > 0)) return;
    m_length = L;
    m_closed = c.IsClosed();
    const int n = std::max(16, samples);
    std::vector<double> lens;
    for (int i = 0; i <= n; ++i) lens.push_back(L * i / n);
    const auto ts = parametersAtLengths(c, lens);
    if (ts.size() != lens.size()) {
        m_length = 0;
        return;
    }
    for (size_t i = 0; i < ts.size(); ++i) {
        m_s.push_back(lens[i]);
        m_p.push_back(c.PointAt(ts[i]));
        m_t.push_back(unitOr(c.TangentAt(ts[i]), ON_3dVector::XAxis));
    }
    ON_3dPoint mid(0, 0, 0);
    for (size_t i = 0; i + (m_closed ? 1 : 0) < m_p.size(); ++i) mid += m_p[i];
    m_mid = mid / double(m_p.size() - (m_closed ? 1 : 0));
    ON_Plane pl;
    m_planar = c.IsPlanar(&pl, 1e-6 * (1 + L));
    if (up && up->IsValid() && up->Length() > 0) {
        const ON_3dVector u = unitOr(*up, ON_3dVector::ZAxis);
        for (const auto& t : m_t) m_z.push_back(unitOr(u - (u * t) * t, squareTo(t)));
    } else if (m_planar) {
        ON_3dVector u = pl.zaxis;
        if (u.z < -1e-9 || (std::abs(u.z) <= 1e-9 && (u.y < -1e-9 || (std::abs(u.y) <= 1e-9 && u.x < 0)))) u = -u;
        for (const auto& t : m_t) m_z.push_back(unitOr(u - (u * t) * t, squareTo(t)));
    } else {
        // Turned as little as it can: each "up" carried from the last.
        ON_3dVector z = ON_3dVector::ZAxis;
        if (std::abs(z * m_t[0]) > 0.9) z = ON_3dVector::YAxis;
        z = unitOr(z - (z * m_t[0]) * m_t[0], squareTo(m_t[0]));
        for (const auto& t : m_t) {
            z = unitOr(z - (z * t) * t, squareTo(t));
            m_z.push_back(z);
        }
    }
}

ON_Plane CurveFrames::at(double len) const
{
    if (m_s.empty()) return ON_xy_plane;
    if (m_closed) {
        len = std::fmod(len, m_length);
        if (len < 0) len += m_length;
    }
    len = std::clamp(len, 0.0, m_length);
    const size_t n = m_s.size() - 1;
    size_t i = std::min(n - 1, size_t(len / m_length * double(n)));
    const double f = std::clamp((len - m_s[i]) / std::max(1e-300, m_s[i + 1] - m_s[i]), 0.0, 1.0);
    const ON_3dPoint p = (1 - f) * m_p[i] + f * m_p[i + 1];
    const ON_3dVector t = unitOr((1 - f) * m_t[i] + f * m_t[i + 1], m_t[i]);
    ON_3dVector z = (1 - f) * m_z[i] + f * m_z[i + 1];
    z = unitOr(z - (z * t) * t, squareTo(t));
    const ON_3dVector y = ON_CrossProduct(z, t);
    ON_Plane out(p, t, y);
    return out;
}

// ---------------------------------------------------------------- loftRows, tubes, rings

std::unique_ptr<ON_Brep> loftRows(const std::vector<std::vector<ON_3dPoint>>& rows, bool smooth, bool closedAlong, double tol)
{
    const int m = int(rows.size());
    if (m < (closedAlong ? 3 : 2)) return nullptr;
    const int n = int(rows[0].size());
    if (n < 3) return nullptr;
    for (const auto& r : rows)
        if (int(r.size()) != n) return nullptr;
    // u: across the section; v: along.
    const int ou = smooth ? 4 : 2;
    const int cu = smooth ? n + 3 : n + 1;
    const int ov = closedAlong ? 4 : std::min(4, m);
    const int cv = closedAlong ? m + 3 : m;
    auto srf = std::make_unique<ON_NurbsSurface>(3, false, ou, ov, cu, cv);
    const auto ku = smooth ? periodicKnots(ou, cu) : clampedKnots(ou, cu);
    const auto kv = closedAlong ? periodicKnots(ov, cv) : clampedKnots(ov, cv);
    for (size_t k = 0; k < ku.size(); ++k) srf->SetKnot(0, int(k), ku[k]);
    for (size_t k = 0; k < kv.size(); ++k) srf->SetKnot(1, int(k), kv[k]);
    for (int i = 0; i < cu; ++i)
        for (int j = 0; j < cv; ++j) srf->SetCV(i, j, rows[size_t(j % m)][size_t(i % n)]);
    auto b = std::make_unique<ON_Brep>();
    ON_NurbsSurface* raw = srf.release();
    if (!b->Create(raw)) {
        delete raw;
        return nullptr;
    }
    if (!closedAlong) {
        CapResult cap = capPlanarHoles(*b, std::max(tol, 1e-9));
        if (!cap.brep) return nullptr;
        b = std::move(cap.brep);
    }
    if (b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return b;
}

namespace {

// Frames at the points (tangent by the neighbours, the normal carried along; closed: the twist left spread round).
void transport(const std::vector<ON_3dPoint>& pts, bool closed, std::vector<ON_3dVector>& T, std::vector<ON_3dVector>& N,
               std::vector<ON_3dVector>& B)
{
    const int m = int(pts.size());
    T.assign(size_t(m), ON_3dVector::XAxis), N = T, B = T;
    for (int j = 0; j < m; ++j) {
        const ON_3dPoint a = closed ? pts[size_t((j + m - 1) % m)] : pts[size_t(std::max(0, j - 1))];
        const ON_3dPoint b = closed ? pts[size_t((j + 1) % m)] : pts[size_t(std::min(m - 1, j + 1))];
        T[size_t(j)] = unitOr(b - a, ON_3dVector::XAxis);
    }
    N[0] = squareTo(T[0]);
    for (int j = 1; j < m; ++j) {
        const ON_3dVector n = N[size_t(j - 1)] - (N[size_t(j - 1)] * T[size_t(j)]) * T[size_t(j)];
        N[size_t(j)] = unitOr(n, squareTo(T[size_t(j)]));
    }
    if (closed) {
        ON_3dVector last = N[size_t(m - 1)] - (N[size_t(m - 1)] * T[0]) * T[0];
        last.Unitize();
        const double gap = std::atan2(ON_CrossProduct(last, N[0]) * T[0], last * N[0]);
        for (int j = 0; j < m; ++j) {
            ON_Xform rot;
            rot.Rotation(gap * j / m, T[size_t(j)], ON_3dPoint::Origin);
            N[size_t(j)] = rot * N[size_t(j)];
        }
    }
    for (int j = 0; j < m; ++j) B[size_t(j)] = ON_CrossProduct(T[size_t(j)], N[size_t(j)]);
}

}  // namespace

std::unique_ptr<ON_Brep> tubeThrough(const std::vector<ON_3dPoint>& pts, const std::vector<double>& radii, bool closed, double tol)
{
    const int m = int(pts.size());
    if (m < (closed ? 3 : 2) || radii.size() != pts.size()) return nullptr;
    std::vector<ON_3dVector> T, N, B;
    transport(pts, closed, T, N, B);
    const int k = 12;
    // The periodic cubic through k points on a circle runs inside it by (2 + cos(2 pi / k)) / 3.
    const double grow = 3.0 / (2.0 + std::cos(2 * ON_PI / k));
    std::vector<std::vector<ON_3dPoint>> rows;
    for (int j = 0; j < m; ++j) {
        std::vector<ON_3dPoint> row;
        const double r = radii[size_t(j)] * grow;
        for (int i = 0; i < k; ++i) {
            const double a = 2 * ON_PI * i / k;
            row.push_back(pts[size_t(j)] + r * (std::cos(a) * N[size_t(j)] + std::sin(a) * B[size_t(j)]));
        }
        rows.push_back(std::move(row));
    }
    return loftRows(rows, true, closed, tol);
}

namespace {

std::vector<ON_2dVector> mitres(const std::vector<ON_2dPoint>& o)
{
    const size_t n = o.size();
    std::vector<ON_2dVector> mit(n);
    for (size_t i = 0; i < n; ++i) {
        ON_2dVector e1 = o[i] - o[(i + n - 1) % n], e2 = o[(i + 1) % n] - o[i];
        e1.Unitize(), e2.Unitize();
        const ON_2dVector n1(e1.y, -e1.x), n2(e2.y, -e2.x);
        const double d = 1 + n1 * n2;
        ON_2dVector m = d > 1e-6 ? (n1 + n2) / d : n1;
        if (m.Length() > 4) m = m * (4 / m.Length());
        mit[i] = m;
    }
    return mit;
}

}  // namespace

std::unique_ptr<ON_Brep> outlineRings(const std::vector<ON_2dPoint>& o, const std::vector<std::pair<double, double>>& prof, const ON_Plane& f,
                                      bool capped)
{
    const size_t n = o.size();
    if (n < 3 || prof.size() < 2) return nullptr;
    const auto mit = mitres(o);
    std::vector<ON_3dPoint> pts;
    for (const auto& [d, z] : prof)
        for (size_t i = 0; i < n; ++i) {
            const ON_2dPoint q = o[i] + d * mit[i];
            pts.push_back(f.PointAt(q.x, q.y) + f.zaxis * z);
        }
    const int m = int(prof.size()), N = int(n);
    std::vector<std::vector<int>> faces;
    const int rings = capped ? m - 1 : m;
    for (int a = 0; a < rings; ++a)
        for (int i = 0; i < N; ++i) {
            const int b = (a + 1) % m, j = (i + 1) % N;
            faces.push_back({a * N + i, b * N + i, b * N + j, a * N + j});
        }
    if (capped) {
        std::vector<int> first, last;
        for (int i = 0; i < N; ++i) first.push_back(i);
        for (int i = N - 1; i >= 0; --i) last.push_back((m - 1) * N + i);
        faces.push_back(first);
        faces.push_back(last);
    }
    double vol = 0;
    for (const auto& fc : faces)
        for (size_t i = 1; i + 1 < fc.size(); ++i)
            vol += ON_3dVector(pts[size_t(fc[0])]) * ON_CrossProduct(ON_3dVector(pts[size_t(fc[i])]), ON_3dVector(pts[size_t(fc[i + 1])]));
    if (vol < 0)
        for (auto& fc : faces) std::reverse(fc.begin(), fc.end());
    double size = 0;
    for (const auto& p : o) size = std::max(size, std::hypot(p.x, p.y));
    return polyhedronBrep(pts, faces, 1e-7 * (1 + f.origin.DistanceTo(ON_3dPoint::Origin)) + 1e-9 * (1 + size));
}

bool polygonOf(const ON_Curve& c, std::vector<ON_2dPoint>& poly, ON_Plane& plane, int most)
{
    poly.clear();
    const double L = arcLength(c, c.Domain().Min(), c.Domain().Max());
    if (!(L > 0) || !c.IsClosed()) return false;
    std::vector<ON_3dPoint> pts;
    ON_Polyline pl;
    if (c.IsPolyline(&pl) >= 4) {
        for (int i = 0; i + 1 < pl.Count(); ++i) pts.push_back(pl[i]);
    } else {
        const int n = std::max(16, most);
        std::vector<double> lens;
        for (int i = 0; i < n; ++i) lens.push_back(L * i / n);
        for (double t : parametersAtLengths(c, lens)) pts.push_back(c.PointAt(t));
    }
    if (pts.size() < 3) return false;
    ON_3dPoint mid(0, 0, 0);
    for (const auto& p : pts) mid += p;
    mid = mid / double(pts.size());
    ON_Plane fit;
    if (!c.IsPlanar(&fit, 1e-6 * (1 + L))) fit = ON_Plane(mid, ON_3dVector::ZAxis);
    ON_3dVector z = fit.zaxis;
    if (z.z < -1e-9 || (std::abs(z.z) <= 1e-9 && (z.y < -1e-9 || (std::abs(z.y) <= 1e-9 && z.x < 0)))) z = -z;
    // x: the world's x laid in the plane (its y when x stands across it).
    ON_3dVector x = ON_3dVector::XAxis - (ON_3dVector::XAxis * z) * z;
    if (x.Length() < 0.3) x = ON_3dVector::YAxis - (ON_3dVector::YAxis * z) * z;
    x.Unitize();
    plane = ON_Plane(mid, x, ON_CrossProduct(z, x));
    for (const auto& p : pts) {
        double u = 0, v = 0;
        plane.ClosestPointTo(p, &u, &v);
        poly.emplace_back(u, v);
    }
    double area = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const auto& a = poly[i];
        const auto& b = poly[(i + 1) % poly.size()];
        area += a.x * b.y - b.x * a.y;
    }
    if (area < 0) std::reverse(poly.begin(), poly.end());
    // The middle by area.
    double A = 0, cx = 0, cy = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const auto& a = poly[i];
        const auto& b = poly[(i + 1) % poly.size()];
        const double cr = a.x * b.y - b.x * a.y;
        A += cr, cx += (a.x + b.x) * cr, cy += (a.y + b.y) * cr;
    }
    if (std::abs(A) > 1e-300) {
        cx /= 3 * A, cy /= 3 * A;
        plane.origin = plane.PointAt(cx, cy);
        plane.UpdateEquation();
        for (auto& p : poly) p.x -= cx, p.y -= cy;
    }
    return true;
}

// ---------------------------------------------------------------- outline points

const std::vector<std::string>& pointRuleNames()
{
    static const std::vector<std::string> n{"Six", "Cross", "Symmetric", "Diagonal", "Count", "Free"};
    return n;
}
std::optional<PointRule> pointRuleNamed(const std::string& text)
{
    const int i = namedIndex(text, pointRuleNames());
    if (i < 0) return std::nullopt;
    return PointRule(i);
}

namespace {

// A polygon walked by length: position s (0..perimeter) to a point, and the length at a ray's crossing.
struct Walk {
    std::vector<ON_2dPoint> p;
    std::vector<double> s;  // length at each corner (s[n] = perimeter)
    double total = 0;
    explicit Walk(const std::vector<ON_2dPoint>& poly) : p(poly)
    {
        s.push_back(0);
        for (size_t i = 0; i < p.size(); ++i) s.push_back(s.back() + p[i].DistanceTo(p[(i + 1) % p.size()]));
        total = s.back();
    }
    ON_2dPoint at(double len) const
    {
        len = std::fmod(len, total);
        if (len < 0) len += total;
        size_t i = size_t(std::upper_bound(s.begin(), s.end(), len) - s.begin());
        i = i == 0 ? 0 : i - 1;
        i = std::min(i, p.size() - 1);
        const double f = (len - s[i]) / std::max(1e-300, s[i + 1] - s[i]);
        return p[i] + f * (p[(i + 1) % p.size()] - p[i]);
    }
    // The outermost crossing of the ray from the origin along d: its length along the polygon.
    double ray(const ON_2dVector& d) const
    {
        double best = -1, where = 0;
        for (size_t i = 0; i < p.size(); ++i) {
            const ON_2dPoint a = p[i], b = p[(i + 1) % p.size()];
            const ON_2dVector e = b - a;
            const double den = d.x * e.y - d.y * e.x;
            if (std::abs(den) < 1e-300) continue;
            // a + e f = d r
            const double r = (a.x * e.y - a.y * e.x) / den;
            const double f = (a.x * d.y - a.y * d.x) / den;
            if (r > 0 && f >= -1e-12 && f <= 1 + 1e-12 && r > best) best = r, where = s[i] + std::clamp(f, 0.0, 1.0) * (s[i + 1] - s[i]);
        }
        return where;
    }
};

ON_2dVector clockDir(double degreesFromTop)
{
    const double a = degreesFromTop * ON_PI / 180;
    return ON_2dVector(std::sin(a), std::cos(a));
}

}  // namespace

std::vector<OutlinePoint> outlinePoints(const ON_Curve& c, const OutlinePointSettings& s, ON_Plane* planeOut, std::string* why)
{
    std::vector<OutlinePoint> out;
    std::vector<ON_2dPoint> poly;
    ON_Plane plane;
    if (!polygonOf(c, poly, plane, 720)) {
        if (why) *why = "The outline must be a closed curve.";
        return out;
    }
    if (planeOut) *planeOut = plane;
    const Walk w(poly);
    std::vector<double> lens;  // along the polygon (counterclockwise)
    auto byRay = [&](double deg) { lens.push_back(w.ray(clockDir(deg))); };
    switch (s.rule) {
    case PointRule::Six:
        for (int k = 0; k < 6; ++k) byRay(s.angle + 60.0 * k);
        break;
    case PointRule::Cross:
        for (int k = 0; k < 4; ++k) byRay(s.angle + 90.0 * k);
        break;
    case PointRule::Diagonal: {
        double hx = 0, hy = 0;
        for (const auto& q : poly) hx = std::max(hx, std::abs(q.x)), hy = std::max(hy, std::abs(q.y));
        const double a = std::atan2(hx, hy) * 180 / ON_PI;
        for (double d : {a, 180 - a, 180 + a, 360 - a}) byRay(s.angle + d);
        break;
    }
    case PointRule::Count: {
        const int n = std::max(1, s.count);
        const double s0 = w.ray(clockDir(s.angle));
        // Clockwise, as a clock: back along the counterclockwise polygon.
        for (int k = 0; k < n; ++k) lens.push_back(s0 - w.total * k / n);
        break;
    }
    case PointRule::Symmetric: {
        const int n = std::max(1, s.count);
        const double top = w.ray(clockDir(s.angle)), bottom = w.ray(clockDir(s.angle + 180));
        // Right half: clockwise from the top to the bottom; left half: counterclockwise.
        double right = std::fmod(top - bottom + 2 * w.total, w.total), left = w.total - right;
        std::vector<double> fs;
        if (n % 2) {
            lens.push_back(top);
            for (int k = 1; k <= (n - 1) / 2; ++k) fs.push_back(2.0 * k / n);
        } else {
            for (int k = 0; k < n / 2; ++k) fs.push_back((2.0 * k + 1) / n);
        }
        for (double f : fs) {
            lens.push_back(top - f * right);
            lens.push_back(top + f * left);
        }
        break;
    }
    case PointRule::Free:
        for (double a : s.at) byRay(s.angle + a);
        if (s.at.empty() && why) *why = "Free: give the angles (degrees from the top, clockwise).";
        break;
    }
    for (double len : lens) {
        const ON_2dPoint q = w.at(len);
        ON_3dPoint p = plane.PointAt(q.x, q.y);
        double t = closestParameter(c, p);
        p = c.PointAt(t);
        // The way round counterclockwise in the plane, and out (its right).
        const ON_2dPoint q2 = w.at(len + 1e-4 * w.total), q1 = w.at(len - 1e-4 * w.total);
        ON_2dVector tg = q2 - q1;
        tg.Unitize();
        const ON_2dVector ou(tg.y, -tg.x);
        OutlinePoint op;
        op.tangent = tg.x * plane.xaxis + tg.y * plane.yaxis;
        op.outward = ou.x * plane.xaxis + ou.y * plane.yaxis;
        op.p = p - s.inset * op.outward;
        op.t = t;
        out.push_back(op);
    }
    return out;
}

// ---------------------------------------------------------------- placing modes

const std::vector<std::string>& placeModeNames()
{
    static const std::vector<std::string> n{"Auto", "Fixed", "Gradient", "Specified", "Between", "Crossings", "Anchors", "Rectangle",
                                            "Staggered", "Range", "Carats"};
    return n;
}
std::optional<PlaceMode> placeModeNamed(const std::string& text)
{
    const int i = namedIndex(text, placeModeNames());
    if (i < 0) return std::nullopt;
    return PlaceMode(i);
}

std::function<double(double)> gradedSize(double mid, double end, bool closed)
{
    return [=](double u) {
        const double w = closed ? 0.5 - 0.5 * std::cos(2 * ON_PI * u) : std::sin(ON_PI * std::clamp(u, 0.0, 1.0));
        return end + (mid - end) * w;
    };
}

Layout layoutBySize(double L, bool closed, const std::function<double(double)>& sizeAt, double gap, int count)
{
    Layout out;
    if (!(L > 0)) return out;
    auto sizes = [&](int n) {
        std::vector<double> s;
        for (int i = 0; i < n; ++i) s.push_back(std::max(1e-12, sizeAt((i + 0.5) / n)));
        return s;
    };
    auto need = [&](const std::vector<double>& s) {
        double t = 0;
        for (double x : s) t += x;
        return t + gap * double(closed ? s.size() : s.size() - 1);
    };
    int n = count;
    if (n <= 0) {
        n = 0;
        double smallest = ON_DBL_MAX;
        for (int i = 0; i <= 16; ++i) smallest = std::min(smallest, std::max(1e-12, sizeAt(i / 16.0)));
        const int most = int(std::min(20000.0, L / (smallest + std::max(0.0, gap)) + 3));
        for (int k = 1; k <= most; ++k)
            if (need(sizes(k)) <= L * (1 + 1e-9)) n = k;
            else if (n > 0) break;
        if (n == 0) return out;
    }
    std::vector<double> s = sizes(n);
    const int slots = closed ? n : n - 1;
    double sum = 0;
    for (double x : s) sum += x;
    double g = gap;
    if (sum + gap * slots > L) {
        const double f = std::max(1e-6, (L - gap * slots) / sum);
        for (double& x : s) x *= f;
        sum *= f;
    }
    if (slots > 0) g = (L - sum) / slots;
    double x = closed ? 0 : (n == 1 ? L / 2 : s[0] / 2);
    for (int i = 0; i < n; ++i) {
        if (i > 0) x += s[size_t(i - 1)] / 2 + g + s[size_t(i)] / 2;
        out.at.push_back(x);
        out.sizes.push_back(s[size_t(i)]);
    }
    return out;
}

double gemWidthForCarats(const GemSpec& base, double carats)
{
    if (!(carats > 0)) return 0;
    const double ratio = base.width > 0 ? base.length / base.width : 1;
    auto ct = [&](double w) {
        GemSpec g = standardGem(base.cut, w, gemCutIsSquare(base.cut) ? 0 : w * ratio);
        g.material = base.material;
        return gemCarats(g);
    };
    double lo = 0.05, hi = 60;
    if (ct(hi) < carats) return 0;
    for (int i = 0; i < 80; ++i) {
        const double m = 0.5 * (lo + hi);
        (ct(m) < carats ? lo : hi) = m;
    }
    return 0.5 * (lo + hi);
}

namespace {

st::Placement standing(const PlaceRequest& r, const ON_3dPoint& p, const ON_3dVector& tan, double size, const ON_3dVector& up)
{
    st::Placement pl;
    pl.at = p, pl.normal = up, pl.along = tan, pl.size = size;
    if (r.surface) {
        ON_3dPoint q;
        ON_3dVector m;
        if (surfaceFrameAt(*r.surface, p, q, m)) pl.at = q, pl.normal = m;
    }
    return pl;
}

void alongCurve(const PlaceRequest& r, const ON_Curve& c, double from, double to, const std::function<double(double)>& sizeAt, bool closed,
                std::vector<st::Placement>& out)
{
    const double span = to - from;
    const Layout lay = layoutBySize(span, closed, sizeAt, r.gap, r.count);
    std::vector<double> lens;
    for (double a : lay.at) lens.push_back(from + a);
    const auto ts = parametersAtLengths(c, lens);
    for (size_t i = 0; i < ts.size() && i < lay.sizes.size(); ++i) out.push_back(standing(r, c.PointAt(ts[i]), c.TangentAt(ts[i]), lay.sizes[i], r.up));
}

// Distance from a point to a polygon's edges.
double edgeDistance(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    double best = ON_DBL_MAX;
    for (size_t i = 0; i < poly.size(); ++i) {
        const ON_2dPoint a = poly[i], b = poly[(i + 1) % poly.size()];
        const ON_2dVector e = b - a;
        const double f = std::clamp(((p - a) * e) / std::max(1e-300, e * e), 0.0, 1.0);
        best = std::min(best, p.DistanceTo(a + f * e));
    }
    return best;
}

bool inside(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
        if ((poly[i].y > p.y) != (poly[j].y > p.y) && p.x < (poly[j].x - poly[i].x) * (p.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
            in = !in;
    return in;
}

}  // namespace

std::vector<st::Placement> placeByMode(const PlaceRequest& r, std::string* why)
{
    std::vector<st::Placement> out;
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return std::vector<st::Placement>{};
    };
    const double size = std::max(1e-9, r.size);
    switch (r.mode) {
    case PlaceMode::Auto:
    case PlaceMode::Fixed:
    case PlaceMode::Carats:
    case PlaceMode::Crossings:
    case PlaceMode::Gradient: {
        if (r.curves.empty()) return fail("Curves: no curve.");
        for (const ON_Curve* c : r.curves) {
            if (!c) continue;
            const double L = arcLength(*c, c->Domain().Min(), c->Domain().Max());
            if (!(L > 0)) continue;
            std::function<double(double)> f = [size](double) { return size; };
            if (r.mode == PlaceMode::Gradient) f = gradedSize(size, r.sizeTo > 0 ? r.sizeTo : 0.5 * size, c->IsClosed());
            alongCurve(r, *c, 0, L, f, c->IsClosed(), out);
        }
        break;
    }
    case PlaceMode::Range: {
        if (r.curves.empty()) return fail("Curves: no curve.");
        double a = r.at.size() >= 1 ? r.at[0] : 0.25, b = r.at.size() >= 2 ? r.at[1] : 0.75;
        if (a > b) std::swap(a, b);
        a = std::clamp(a, 0.0, 1.0), b = std::clamp(b, 0.0, 1.0);
        if (!(b > a)) return fail("Range: At gives two shares along the curve, from and to (0 to 1).");
        for (const ON_Curve* c : r.curves) {
            if (!c) continue;
            const double L = arcLength(*c, c->Domain().Min(), c->Domain().Max());
            const double to = r.sizeTo > 0 ? r.sizeTo : size;
            alongCurve(r, *c, a * L, b * L, [=](double u) { return size + (to - size) * u; }, false, out);
        }
        break;
    }
    case PlaceMode::Specified: {
        if (r.curves.empty()) return fail("Curves: no curve.");
        if (r.at.empty()) return fail("Specified: At gives the places, as shares along the curve (0 to 1).");
        for (const ON_Curve* c : r.curves) {
            if (!c) continue;
            const double L = arcLength(*c, c->Domain().Min(), c->Domain().Max());
            std::vector<double> lens;
            for (double u : r.at) lens.push_back(std::clamp(u, 0.0, 1.0) * L);
            const auto ts = parametersAtLengths(*c, lens);
            for (size_t i = 0; i < ts.size(); ++i) {
                const double f = r.at.size() > 1 ? double(i) / double(r.at.size() - 1) : 0;
                const double sz = r.sizeTo > 0 ? size + (r.sizeTo - size) * f : size;
                out.push_back(standing(r, c->PointAt(ts[i]), c->TangentAt(ts[i]), sz, r.up));
            }
        }
        break;
    }
    case PlaceMode::Between: {
        const ON_Curve* a = r.curves.empty() ? nullptr : r.curves[0];
        const ON_Curve* b = r.second ? r.second : (r.curves.size() > 1 ? r.curves[1] : nullptr);
        if (!a || !b) return fail("Between: two curves (Curves and Second, or two Curves).");
        // The middle line between the rails, sampled, and the room across it.
        const double La = arcLength(*a, a->Domain().Min(), a->Domain().Max());
        const int n = 400;
        std::vector<double> lens;
        for (int i = 0; i <= n; ++i) lens.push_back(La * i / n);
        const auto ts = parametersAtLengths(*a, lens);
        std::vector<ON_3dPoint> mid;
        std::vector<double> width, ms;
        for (double t : ts) {
            const ON_3dPoint pa = a->PointAt(t), pb = b->PointAt(closestParameter(*b, pa));
            mid.push_back(0.5 * (pa + pb));
            width.push_back(pa.DistanceTo(pb));
            ms.push_back(ms.empty() ? 0 : ms.back() + mid.back().DistanceTo(mid[mid.size() - 2]));
        }
        const double L = ms.back();
        if (!(L > 0)) return fail("Between: the curves have no length.");
        auto sample = [&](double len, ON_3dPoint& p, ON_3dVector& t) {
            len = std::clamp(len, 0.0, L);
            size_t i = size_t(std::upper_bound(ms.begin(), ms.end(), len) - ms.begin());
            i = std::clamp<size_t>(i, 1, ms.size() - 1);
            const double f = (len - ms[i - 1]) / std::max(1e-300, ms[i] - ms[i - 1]);
            p = mid[i - 1] + f * (mid[i] - mid[i - 1]);
            t = unitOr(mid[i] - mid[i - 1], ON_3dVector::XAxis);
            return width[i - 1] + f * (width[i] - width[i - 1]);
        };
        auto fit = [&](double w) {
            double s = w - 2 * r.gap;
            if (r.sizeTo > 0) s = std::min(s, std::max(size, r.sizeTo));
            return s;
        };
        // Walk along: each piece as wide as the room where it stands, less a gap each side.
        ON_3dPoint p;
        ON_3dVector t;
        const double least = 0.3 * size;
        auto sizeAt = [&](double len) { return std::max(least, fit(sample(len, p, t))); };
        double x = 0;
        for (int k = 0; k < 4; ++k) x = sizeAt(x) / 2;
        for (int guard = 0; guard < 100000; ++guard) {
            const double s = sizeAt(x);
            if (x + s / 2 > L + 1e-9 * (1 + L)) break;
            const double room = fit(sample(x, p, t));
            if (room >= least) out.push_back(standing(r, p, t, room, r.up));
            if (r.count > 0 && int(out.size()) >= r.count) break;
            double next = x + s + r.gap;
            for (int k = 0; k < 4; ++k) next = x + s / 2 + r.gap + sizeAt(next) / 2;
            x = next;
        }
        if (out.empty()) return fail("Between: no room between the curves for even one piece.");
        break;
    }
    case PlaceMode::Anchors: {
        if (r.anchors.empty()) return fail("Anchors: no points.");
        for (size_t i = 0; i < r.anchors.size(); ++i) {
            const ON_3dPoint& p = r.anchors[i];
            ON_3dVector tan = ON_3dVector::XAxis;
            double best = ON_DBL_MAX;
            for (const ON_Curve* c : r.curves) {
                if (!c) continue;
                const double t = closestParameter(*c, p);
                const double d = c->PointAt(t).DistanceTo(p);
                if (d < best) best = d, tan = c->TangentAt(t);
            }
            const double f = r.anchors.size() > 1 ? double(i) / double(r.anchors.size() - 1) : 0;
            out.push_back(standing(r, p, tan, r.sizeTo > 0 ? size + (r.sizeTo - size) * f : size, r.up));
        }
        break;
    }
    case PlaceMode::Rectangle:
    case PlaceMode::Staggered: {
        if (r.curves.empty() || !r.curves[0]) return fail("Rectangle: a closed curve to fill.");
        std::vector<ON_2dPoint> poly;
        ON_Plane plane;
        if (!polygonOf(*r.curves[0], poly, plane, 400)) return fail("Rectangle: the curve must be closed.");
        const bool stag = r.mode == PlaceMode::Staggered;
        const double pitch = size + std::max(0.0, r.gap), rowStep = stag ? pitch * std::sqrt(3.0) / 2 : pitch;
        double x0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y0 = ON_DBL_MAX, y1 = -ON_DBL_MAX;
        for (const auto& q : poly) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
        int rows = int(std::floor((y1 - y0 - size) / rowStep)) + 1;
        if (r.rows > 0) rows = std::min(rows, r.rows);
        const int cols = int(std::floor((x1 - x0 - size) / pitch)) + 1;
        if (rows < 1 || cols < 1) return fail("Rectangle: not even one piece fits.");
        const double ym = 0.5 * (y0 + y1) - 0.5 * (rows - 1) * rowStep;
        const double xm = 0.5 * (x0 + x1) - 0.5 * (cols - 1) * pitch;
        for (int j = 0; j < rows; ++j) {
            const bool odd = stag && j % 2;
            for (int i = 0; i < cols + (odd ? 1 : 0); ++i) {
                const ON_2dPoint q(xm + i * pitch - (odd ? 0.5 * pitch : 0), ym + j * rowStep);
                if (!inside(poly, q) || edgeDistance(poly, q) < 0.5 * size - 1e-9 * (1 + size)) continue;
                out.push_back(standing(r, plane.PointAt(q.x, q.y), plane.xaxis, size, plane.zaxis));
            }
        }
        if (out.empty()) return fail("Rectangle: not even one piece fits inside the curve.");
        break;
    }
    }
    return out;
}

}  // namespace dn::jewelnodes
