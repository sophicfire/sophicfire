// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-2: the sheet over a surface, Ornament, Dome and Hinge. See ScaleDecor.h. (Relief, Lattice and TextOn are in
// ScaleDecorSurface.cpp.)
#include "core/ScaleDecor.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/CountLimit.h"
#include "core/CurveMath.h"
#include "core/Offset.h"
#include "core/ScaleToolsDoc.h"
#include "core/SurfaceTools.h"
#include "core/Sweep.h"
#include "core/ThroughPoints.h"
#include "core/ExtrudeVariants.h"

namespace dn::scaletools {

namespace {

std::string lowerText(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

// A name from a list by any case, exactly or by a unique start.
int namedIndex(const std::string& text, const std::vector<const char*>& names)
{
    const std::string t = lowerText(text);
    if (t.empty()) return -1;
    int found = -1, starts = 0;
    for (size_t i = 0; i < names.size(); ++i) {
        const std::string n = lowerText(names[i]);
        if (n == t) return int(i);
        if (n.rfind(t, 0) == 0) found = int(i), ++starts;
    }
    return starts == 1 ? found : -1;
}

// A result with its reason, moved out (results hold unique pointers).
template <class R>
R fail(R& r, std::string why)
{
    r.why = std::move(why);
    return std::move(r);
}

// A point in a frame's local (y, z) plane.
struct Q {
    double x, y;
};

ON_3dVector unitOr(ON_3dVector v, const ON_3dVector& fallback)
{
    return v.Unitize() ? v : fallback;
}

// Any unit vector square to `d`.
ON_3dVector squareTo(const ON_3dVector& d)
{
    ON_3dVector p;
    p.PerpendicularTo(d);
    return unitOr(p, ON_3dVector::XAxis);
}

std::unique_ptr<ON_Brep> sphereBrep(const ON_3dPoint& c, double r)
{
    return std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(c, r)));
}

std::unique_ptr<ON_Brep> cylinderBrep(const ON_3dPoint& base, const ON_3dVector& dir, double r, double h)
{
    ON_Cylinder cyl(ON_Circle(ON_Plane(base, dir), r), h);
    return std::unique_ptr<ON_Brep>(ON_BrepCylinder(cyl, true, true));
}

std::unique_ptr<ON_Brep> boxBrepFrom(const ON_Plane& f, double x0, double x1, double y0, double y1, double z0, double z1)
{
    ON_3dPoint k[8];
    const double xs[2] = {x0, x1}, ys[2] = {y0, y1}, zs[2] = {z0, z1};
    const int order[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (int z = 0; z < 2; ++z)
        for (int i = 0; i < 4; ++i) k[z * 4 + i] = f.PointAt(xs[order[i][0]], ys[order[i][1]], zs[z]);
    return std::unique_ptr<ON_Brep>(ON_BrepBox(k));
}

// A closed curve in a frame's yz plane (local y along `y`, z along `z`) from a 2D polyline-and-Bezier description.
std::unique_ptr<ON_NurbsCurve> nurbsThrough(const std::vector<ON_3dPoint>& cvs, int order)
{
    auto c = std::make_unique<ON_NurbsCurve>(3, false, order, int(cvs.size()));
    for (size_t i = 0; i < cvs.size(); ++i) c->SetCV(int(i), cvs[i]);
    c->MakeClampedUniformKnotVector();
    return c;
}

// A closed planar loop in local (y, z) coordinates of `f` (x along the path), from line segments and cubic Beziers:
// each entry a run of points: 2 points a line, 4 a cubic.
std::unique_ptr<ON_Curve> localLoop(const ON_Plane& f, const std::vector<std::vector<Q>>& runs)
{
    auto pc = std::make_unique<ON_PolyCurve>();
    for (const auto& r : runs) {
        std::vector<ON_3dPoint> pts;
        for (const auto& p : r) pts.push_back(f.PointAt(0, p.x, p.y));
        if (pts.size() == 2) {
            if (pts[0].DistanceTo(pts[1]) > 1e-12) pc->Append(new ON_LineCurve(pts[0], pts[1]));
        } else {
            pc->Append(nurbsThrough(pts, int(pts.size())).release());
        }
    }
    return pc;
}

// A half-round (semicircle) from a to b in local (y, z), bulging toward `side`.
void appendArc(ON_PolyCurve& pc, const ON_Plane& f, Q a, Q b, Q through)
{
    ON_Arc arc(f.PointAt(0, a.x, a.y), f.PointAt(0, through.x, through.y), f.PointAt(0, b.x, b.y));
    pc.Append(new ON_ArcCurve(arc));
}

}  // namespace

// ================================================================ SheetMap

SheetMap::Table SheetMap::table(const ON_Surface& s, int dir, double other)
{
    Table t;
    const ON_Interval d = s.Domain(dir);
    t.closed = s.IsClosed(dir);
    const int n = 256;
    ON_3dPoint last = ON_3dPoint::UnsetPoint;
    double run = 0;
    for (int i = 0; i <= n; ++i) {
        const double p = d.ParameterAt(double(i) / n);
        const ON_3dPoint q = dir == 0 ? s.PointAt(p, other) : s.PointAt(other, p);
        if (last.IsValid()) run += q.DistanceTo(last);
        last = q;
        t.t.push_back(p);
        t.s.push_back(run);
    }
    // A collapsed line (a pole): its parameters stand for lengths as they are, so the sheet still spreads.
    if (t.total() < 1e-12)
        for (size_t i = 0; i < t.s.size(); ++i) t.s[i] = t.t[i] - t.t.front();
    return t;
}

double SheetMap::Table::param(double len) const
{
    if (t.size() < 2) return 0;
    const double L = total();
    if (closed && L > 0) {
        len = std::fmod(len, L);
        if (len < 0) len += L;
    }
    if (len <= 0) {
        const double k = (t[1] - t[0]) / std::max(1e-300, s[1] - s[0]);
        return t[0] + k * len;
    }
    if (len >= L) {
        const size_t n = t.size() - 1;
        const double k = (t[n] - t[n - 1]) / std::max(1e-300, s[n] - s[n - 1]);
        return t[n] + k * (len - L);
    }
    const auto it = std::upper_bound(s.begin(), s.end(), len);
    const size_t j = size_t(it - s.begin());
    const size_t i = j - 1;
    const double f = s[j] > s[i] ? (len - s[i]) / (s[j] - s[i]) : 0;
    return t[i] + f * (t[j] - t[i]);
}

double SheetMap::Table::length(double p) const
{
    if (t.size() < 2) return 0;
    if (p <= t.front()) return 0;
    if (p >= t.back()) return total();
    const auto it = std::upper_bound(t.begin(), t.end(), p);
    const size_t j = size_t(it - t.begin()), i = j - 1;
    const double f = (p - t[i]) / (t[j] - t[i]);
    return s[i] + f * (s[j] - s[i]);
}

SheetMap SheetMap::fit(std::shared_ptr<const ON_Surface> s, bool flipped)
{
    SheetMap m;
    if (!s) return m;
    m.m_s = s, m.m_flip = flipped, m.xParam = 0;
    m.m_tx = table(*s, 0, s->Domain(1).Mid());
    m.m_ty = table(*s, 1, s->Domain(0).Mid());
    m.lengthX = m.m_tx.total(), m.lengthY = m.m_ty.total();
    m.closedX = m.m_tx.closed, m.closedY = m.m_ty.closed;
    return m;
}

SheetMap SheetMap::at(std::shared_ptr<const ON_Surface> s, bool flipped, double u0, double v0, int xp, int sx, int sy)
{
    SheetMap m;
    if (!s) return m;
    m.m_s = s, m.m_flip = flipped, m.xParam = xp == 1 ? 1 : 0, m.m_sx = sx < 0 ? -1 : 1, m.m_sy = sy < 0 ? -1 : 1;
    const double px = m.xParam == 0 ? u0 : v0, py = m.xParam == 0 ? v0 : u0;
    m.m_tx = table(*s, m.xParam, py);
    m.m_ty = table(*s, 1 - m.xParam, px);
    m.m_x0 = m.m_tx.length(px), m.m_y0 = m.m_ty.length(py);
    m.lengthX = m.m_tx.total(), m.lengthY = m.m_ty.total();
    m.startX = m.m_sx > 0 ? -m.m_x0 : -(m.lengthX - m.m_x0);
    m.startY = m.m_sy > 0 ? -m.m_y0 : -(m.lengthY - m.m_y0);
    m.closedX = m.m_tx.closed, m.closedY = m.m_ty.closed;
    return m;
}

SheetMap SheetMap::upright(std::shared_ptr<const ON_Surface> s, bool flipped, double u0, double v0, const ON_3dVector& up,
                           const ON_3dVector& otherUp)
{
    if (!s) return {};
    ON_3dPoint p;
    ON_3dVector su, sv, n;
    if (!s->Ev1Der(u0, v0, p, su, sv) || !s->EvNormal(u0, v0, p, n)) return at(s, flipped, u0, v0, 0, 1, 1);
    if (flipped) n = -n;
    ON_3dVector w = std::abs(n * up) < 0.8 ? up : otherUp;
    const ON_3dVector dirs[2] = {unitOr(su, ON_3dVector::XAxis), unitOr(sv, ON_3dVector::YAxis)};
    int yp = 0, sy = 1;
    double best = -2;
    for (int d = 0; d < 2; ++d)
        for (int sg : {1, -1}) {
            const double k = sg * (dirs[d] * w);
            if (k > best) best = k, yp = d, sy = sg;
        }
    const ON_3dVector upv = sy * dirs[yp];
    const ON_3dVector x = ON_CrossProduct(upv, n);
    const int xp = 1 - yp;
    const int sx = x * dirs[xp] >= 0 ? 1 : -1;
    return at(s, flipped, u0, v0, xp, sx, sy);
}

ON_2dPoint SheetMap::uv(double X, double Y) const
{
    const double a = m_tx.param(m_x0 + m_sx * X), b = m_ty.param(m_y0 + m_sy * Y);
    return xParam == 0 ? ON_2dPoint(a, b) : ON_2dPoint(b, a);
}

ON_3dPoint SheetMap::point(double X, double Y, double Z) const
{
    if (!m_s) return ON_3dPoint(X, Y, Z);
    const ON_2dPoint q = uv(X, Y);
    ON_3dPoint p;
    ON_3dVector n;
    if (!m_s->EvNormal(q.x, q.y, p, n)) return m_s->PointAt(q.x, q.y);
    if (m_flip) n = -n;
    return p + Z * n;
}

ON_3dVector SheetMap::normal(double X, double Y) const
{
    if (!m_s) return ON_3dVector::ZAxis;
    const ON_2dPoint q = uv(X, Y);
    ON_3dVector n = m_s->NormalAt(q.x, q.y);
    return m_flip ? -n : n;
}

Morph SheetMap::morph() const
{
    const SheetMap self = *this;
    return [self](const ON_3dPoint& p) { return self.point(p.x, p.y, p.z); };
}

// ================================================================ Ornament

namespace {
const std::vector<const char*>& motifNames()
{
    static const std::vector<const char*> n{"Milgrain", "Rope", "Beads", "Moulding", "EggDart", "Dentil", "Band", "Object", "Profile"};
    return n;
}

// The frame at a length along the path: origin on it, x along it, z up out of the base, y = z x x.
struct PathFrames {
    const ON_Curve& c;
    const UpAt& up;
    double L = 0;
    bool closed = false;
    bool flip = false;
    ON_3dVector lastUp = ON_3dVector::ZAxis;
    ArcLengthTable table;
    double paramAt(double len) const
    {
        if (!(L > 0)) return c.Domain().Min();
        return parametersAtLengths(c, table, {std::clamp(len, 0.0, L)}).front();
    }
    ON_Plane at(double len)
    {
        const double t = paramAt(len);
        const ON_3dPoint p = c.PointAt(t);
        const ON_3dVector tg = unitOr(c.TangentAt(t), ON_3dVector::XAxis);
        ON_3dVector u = up ? up(p, tg) : lastUp;
        u = u - (u * tg) * tg;
        if (!u.Unitize()) u = squareTo(tg);
        lastUp = u;
        ON_3dVector y = ON_CrossProduct(u, tg);
        y.Unitize();
        if (flip) y = -y;
        ON_Plane f(p, tg, y);
        // Keep z along up even when y was flipped (x along the path, z up; a flip mirrors the profile across).
        if (f.zaxis * u < 0) {
            f.xaxis = -f.xaxis;
            f.zaxis = u;
            f.UpdateEquation();
        }
        return f;
    }
};

ON_Xform frameXf(const ON_Plane& f)
{
    ON_Xform x;
    x.Rotation(ON_xy_plane, f);
    return x;
}

// Sweeps a closed profile (made by `make` in the start frame) along the path; capped when the path is open.
std::unique_ptr<ON_Brep> sweepProfile(const ON_Curve& path, PathFrames& frames, const UpAt& up, bool constantUp, const ON_3dVector& upVec,
                                      const std::function<std::unique_ptr<ON_Curve>(const ON_Plane&)>& make, double tol, std::string& why)
{
    const ON_Plane f0 = frames.at(0);
    auto profile = make(f0);
    if (!profile) return nullptr;
    SweepExtras ex;
    SweepFrame kind = SweepFrame::Roadlike;
    if (!constantUp) {
        kind = SweepFrame::AlignWithSurface;
        ex.surfaceNormal = [&path, &up](const ON_3dPoint& p) {
            const double t = closestParameter(path, p);
            return up(path.PointAt(t), path.TangentAt(t));
        };
    }
    const bool closed = path.IsClosed();
    SweepResult r = sweep1(path, {profile.get()}, kind, closed, upVec, tol, std::max(tol * 5, 1e-6), constantUp ? nullptr : &ex);
    if (!r.brep) {
        why = r.error.empty() ? "the profile could not be swept" : r.error;
        return nullptr;
    }
    if (!closed || !r.brep->IsSolid()) {
        CapResult cap = capPlanarHoles(*r.brep, tol);
        if (cap.brep) return std::move(cap.brep);
    }
    return std::move(r.brep);
}

// Points along the path offset in each frame (local y, z): `n` spans (a closed path: n points, the start not repeated).
std::vector<ON_3dPoint> offsetPoints(PathFrames& frames, double L, bool closed, int n, const std::function<ON_2dPoint(double)>& at)
{
    std::vector<ON_3dPoint> pts;
    n = std::max(8, n);
    for (int i = 0; i < (closed ? n : n + 1); ++i) {
        const double len = L * i / n;
        const ON_Plane f = frames.at(len);
        const ON_2dPoint q = at(len);
        pts.push_back(f.PointAt(0, q.x, q.y));
    }
    return pts;
}

// A round tube of radius r round the cubic B-spline whose control points are `pts` (closed: periodic), built straight as
// a NURBS surface: each row the exact circle in a frame that turns as little as it can. Open: flat ends, a closed
// solid. Fitted by no tolerance, so a long helix (a rope's strand) is as easy as a short one.
std::unique_ptr<ON_Brep> tubeAlong(const std::vector<ON_3dPoint>& pts, double r, bool closed, double tol)
{
    const int m = int(pts.size());
    if (m < 4 || !(r > 0)) return nullptr;
    // Frames at the control points: tangents by neighbours, the normal carried along (projection of the last one).
    std::vector<ON_3dVector> T(static_cast<size_t>(m)), N(static_cast<size_t>(m)), B(static_cast<size_t>(m));
    for (int j = 0; j < m; ++j) {
        const ON_3dPoint a = closed ? pts[size_t((j + m - 1) % m)] : pts[size_t(std::max(0, j - 1))];
        const ON_3dPoint b = closed ? pts[size_t((j + 1) % m)] : pts[size_t(std::min(m - 1, j + 1))];
        T[size_t(j)] = unitOr(b - a, ON_3dVector::XAxis);
    }
    N[0] = squareTo(T[0]);
    for (int j = 1; j < m; ++j) {
        ON_3dVector n = N[size_t(j - 1)] - (N[size_t(j - 1)] * T[size_t(j)]) * T[size_t(j)];
        N[size_t(j)] = unitOr(n, squareTo(T[size_t(j)]));
    }
    if (closed) {
        // Spread the twist left at the end (the carried normal against the first) evenly back round.
        ON_3dVector last = N[size_t(m - 1)] - (N[size_t(m - 1)] * T[0]) * T[0];
        last.Unitize();
        double gap = std::atan2(ON_CrossProduct(last, N[0]) * T[0], last * N[0]);
        for (int j = 0; j < m; ++j) {
            ON_Xform rot;
            rot.Rotation(gap * j / m, T[size_t(j)], ON_3dPoint::Origin);
            N[size_t(j)] = rot * N[size_t(j)];
        }
    }
    for (int j = 0; j < m; ++j) B[size_t(j)] = ON_CrossProduct(T[size_t(j)], N[size_t(j)]);
    ON_NurbsCurve circle;
    ON_Circle(ON_xy_plane, 1).GetNurbForm(circle);
    const int cu = circle.CVCount();
    // The rows along v: clamped (open) or periodic (closed), as 4D points so the circle's weights carry.
    std::vector<std::vector<ON_4dPoint>> cols(static_cast<size_t>(cu));
    for (int i = 0; i < cu; ++i) {
        ON_4dPoint h;
        circle.GetCV(i, h);
        for (int j = 0; j < m; ++j) {
            const ON_3dPoint e = pts[size_t(j)] + r * ((h.x / h.w) * N[size_t(j)] + (h.y / h.w) * B[size_t(j)]);
            cols[size_t(i)].push_back(ON_4dPoint(e.x * h.w, e.y * h.w, e.z * h.w, h.w));
        }
    }
    ON_NurbsCurve vRef;
    std::vector<ON_3dPoint> dummy(static_cast<size_t>(m), ON_3dPoint::Origin);
    if (closed) {
        if (!vRef.CreatePeriodicUniformNurbs(3, 4, m, dummy.data())) return nullptr;
    } else {
        vRef.Create(3, false, 4, m);
        for (int j = 0; j < m; ++j) vRef.SetCV(j, dummy[size_t(j)]);
        vRef.MakeClampedUniformKnotVector();
    }
    const int cv = vRef.CVCount();
    auto srf = std::make_unique<ON_NurbsSurface>(3, true, circle.Order(), 4, cu, cv);
    for (int k = 0; k < circle.KnotCount(); ++k) srf->SetKnot(0, k, circle.Knot(k));
    for (int k = 0; k < vRef.KnotCount(); ++k) srf->SetKnot(1, k, vRef.Knot(k));
    for (int i = 0; i < cu; ++i)
        for (int j = 0; j < cv; ++j) srf->SetCV(i, j, cols[size_t(i)][size_t(j % m)]);
    auto b = std::make_unique<ON_Brep>();
    ON_NurbsSurface* raw = srf.release();
    if (!b->Create(raw)) {
        delete raw;
        return nullptr;
    }
    if (!closed) {
        CapResult cap = capPlanarHoles(*b, tol);
        if (cap.brep) return std::move(cap.brep);
    }
    return b;
}

}  // namespace

const char* motifName(Motif m) { return motifNames()[size_t(m)]; }
std::optional<Motif> motifNamed(const std::string& text)
{
    std::string t = lowerText(text);
    if (t == "egg" || t == "egg-and-dart" || t == "egganddart") return Motif::EggDart;
    if (t == "molding" || t == "ogee") return Motif::Moulding;
    if (t == "beading" || t == "bead") return Motif::Milgrain;
    const int i = namedIndex(text, motifNames());
    if (i < 0) return std::nullopt;
    return Motif(i);
}
double motifAcross(Motif m)
{
    switch (m) {
    case Motif::Milgrain: return 1;
    case Motif::Rope: return 2;
    case Motif::Beads: return 1;
    case Motif::Moulding: return 3;
    case Motif::EggDart: return 2;
    case Motif::Dentil: return 1.5;
    case Motif::Band: return 2;
    case Motif::Object:
    case Motif::Profile: return 2;
    }
    return 1;
}
double motifSink(Motif m) { return m == Motif::Milgrain || m == Motif::Rope || m == Motif::Beads ? 0.5 : 0; }

OrnamentResult ornament(const ON_Curve& path, const OrnamentSettings& s, const UpAt& up,
                        const std::vector<std::shared_ptr<const ON_Geometry>>* object, const ON_Curve* profile)
{
    OrnamentResult out;
    const double L = arcLength(path, path.Domain().Min(), path.Domain().Max());
    if (!(L > 0)) return fail(out, "The curve has no length.");
    const double d = s.size;
    if (!(d > 0) && s.motif != Motif::Object && s.motif != Motif::Profile) return fail(out, "The size must be above 0.");
    // Card 58G (item 16): a Jewelry-scale ornament along a 9 m circle (a metre model) was 100 000 motifs, minutes and
    // gigabytes: refused at once with a word on the units.
    if (s.motif != Motif::Profile && d > 0)
        if (std::string many = tooMany(L / std::max(s.pitch > 0 ? s.pitch : d, 1e-12), "motifs", 3000); !many.empty()) return fail(out, many);
    const bool closed = path.IsClosed();
    const double sink = s.sink >= 0 ? s.sink : motifSink(s.motif);
    PathFrames frames{path, up, L, closed, s.flip, ON_3dVector::ZAxis, arcLengthTable(path)};
    // Is "up" the same everywhere (a planar curve with no surface)?
    bool constantUp = true;
    ON_3dVector upVec = ON_3dVector::ZAxis;
    {
        const ON_Plane a = frames.at(0), b = frames.at(L * 0.37), c = frames.at(L * 0.71);
        upVec = a.zaxis;
        constantUp = a.zaxis * b.zaxis > 1 - 1e-9 && a.zaxis * c.zaxis > 1 - 1e-9;
    }
    const double tol = std::max(s.tol, 1e-9);
    // How many along it: a whole number, a closed path round evenly.
    auto stations = [&](double pitch) {
        std::vector<double> at;
        int n = int(std::lround(L / std::max(pitch, 1e-12)));
        n = std::max(closed ? 3 : 1, n);
        out.pitch = L / n, out.count = n;
        for (int i = 0; i < n; ++i) at.push_back(closed ? out.pitch * i : out.pitch * (i + 0.5));
        return at;
    };
    switch (s.motif) {
    case Motif::Milgrain:
    case Motif::Beads: {
        const double r = d / 2, zc = d * (0.5 - sink);
        for (double len : stations(s.pitch > 0 ? s.pitch : (s.motif == Motif::Milgrain ? 1.0 : 1.6) * d)) {
            const ON_Plane f = frames.at(len);
            if (auto b = sphereBrep(f.PointAt(0, 0, zc), r)) out.pieces.push_back(std::move(b));
        }
        if (s.motif == Motif::Beads) {
            // The string: a wire through the beads' middles.
            const auto wire = offsetPoints(frames, L, closed, out.count * 4 + 8, [&](double) { return ON_2dPoint(0, zc); });
            if (auto b = tubeAlong(wire, 0.12 * d, closed, tol)) out.pieces.push_back(std::move(b));
        }
        break;
    }
    case Motif::Rope: {
        const int n = std::clamp(s.strands, 2, 6);
        const double r = d / 4, a = r, zc = d * (0.5 - sink);
        double lay = s.pitch > 0 ? s.pitch : 3.4 * d;
        int turns = std::max(1, int(std::lround(L / lay)));
        if (closed) lay = L / turns;
        out.pitch = lay, out.count = closed ? turns : int(std::ceil(L / lay));
        const int per = 16;
        const int samples = std::max(24, int(std::ceil(L / lay * per)));
        for (int k = 0; k < n; ++k) {
            const auto strand = offsetPoints(frames, L, closed, samples, [&](double len) {
                const double th = 2 * ON_PI * len / lay + 2 * ON_PI * k / n;
                return ON_2dPoint(a * std::cos(th), zc + a * std::sin(th));
            });
            if (auto b = tubeAlong(strand, r, closed, tol)) out.pieces.push_back(std::move(b));
            else if (out.why.empty()) out.why = "a strand could not be made";
        }
        break;
    }
    case Motif::Moulding:
    case Motif::Band:
    case Motif::Profile: {
        std::string why;
        std::function<std::unique_ptr<ON_Curve>(const ON_Plane&)> make;
        if (s.motif == Motif::Moulding) {
            // A cyma (ogee) of our own: W across, H out from the base; the bottom fillet small, the top full.
            const double W = d, H = 0.6 * d, z0 = -H * sink;
            make = [=](const ON_Plane& f) {
                return localLoop(f, {{{-W / 2, z0}, {W / 2, z0}},
                                     {{W / 2, z0}, {W / 2, z0 + H}},
                                     {{W / 2, z0 + H}, {0.38 * W, z0 + H}},
                                     {{0.38 * W, z0 + H}, {0.0, z0 + H}, {0.0, z0 + 0.15 * H}, {-0.38 * W, z0 + 0.15 * H}},
                                     {{-0.38 * W, z0 + 0.15 * H}, {-W / 2, z0 + 0.15 * H}},
                                     {{-W / 2, z0 + 0.15 * H}, {-W / 2, z0}}});
            };
        } else if (s.motif == Motif::Band) {
            // A flat band with round edges (an edge band, a handrail band): W across, 0.4 W out.
            const double W = d, t = 0.4 * d, z0 = -t * sink, rr = t / 2;
            make = [=](const ON_Plane& f) -> std::unique_ptr<ON_Curve> {
                auto pc = std::make_unique<ON_PolyCurve>();
                pc->Append(new ON_LineCurve(f.PointAt(0, -W / 2 + rr, z0), f.PointAt(0, W / 2 - rr, z0)));
                appendArc(*pc, f, {W / 2 - rr, z0}, {W / 2 - rr, z0 + t}, {W / 2, z0 + rr});
                pc->Append(new ON_LineCurve(f.PointAt(0, W / 2 - rr, z0 + t), f.PointAt(0, -W / 2 + rr, z0 + t)));
                appendArc(*pc, f, {-W / 2 + rr, z0 + t}, {-W / 2 + rr, z0}, {-W / 2, z0 + rr});
                return pc;
            };
        } else {
            if (!profile) return fail(out, "No profile curve.");
            ON_Plane pl;
            if (!profile->IsClosed() || !profile->IsPlanar(&pl, tol)) return fail(out, "The profile must be a closed planar curve.");
            // Its up: the plane's axis nearest the world's z; across: the other.
            ON_3dVector py = std::abs(pl.yaxis.z) >= std::abs(pl.xaxis.z) ? pl.yaxis : pl.xaxis;
            if (py.z < 0) py = -py;
            const ON_3dVector px = ON_CrossProduct(py, pl.zaxis);
            ON_BoundingBox bb;
            double y0 = 1e300, y1 = -1e300, x0 = 1e300, x1 = -1e300;
            for (int i = 0; i <= 200; ++i) {
                const ON_3dPoint q = profile->PointAt(profile->Domain().ParameterAt(i / 200.0));
                const ON_3dVector v = q - pl.origin;
                x0 = std::min(x0, v * px), x1 = std::max(x1, v * px), y0 = std::min(y0, v * py), y1 = std::max(y1, v * py);
            }
            const double w = x1 - x0, h = y1 - y0;
            const double k = s.size > 0 && std::max(w, h) > 0 ? s.size / std::max(w, h) : 1;
            const ON_3dPoint base = pl.origin + px * (0.5 * (x0 + x1)) + py * y0;
            const ON_Plane src(base, px, py);  // the profile's own across (x) and up (y)
            make = [=](const ON_Plane& f) -> std::unique_ptr<ON_Curve> {
                std::unique_ptr<ON_Curve> c(profile->DuplicateCurve());
                ON_Xform toLocal;
                toLocal.ChangeBasis(ON_xy_plane, src);
                ON_Xform sc = ON_Xform::DiagonalTransformation(k, k, k);
                ON_Xform drop = ON_Xform::TranslationTransformation(0, -h * k * sink, 0);
                // local (across, up) -> frame (y, z)
                ON_Plane yz(f.origin, f.yaxis, f.zaxis);
                ON_Xform place;
                place.Rotation(ON_xy_plane, yz);
                c->Transform(place * drop * sc * toLocal);
                return c;
            };
        }
        if (auto b = sweepProfile(path, frames, up, constantUp, upVec, make, tol, why)) out.pieces.push_back(std::move(b));
        else out.why = why;
        out.count = 1, out.pitch = L;
        break;
    }
    case Motif::EggDart:
    case Motif::Dentil: {
        // A back strip, and eggs and darts (or blocks) standing on it.
        const double W = d, h = (s.motif == Motif::EggDart ? 0.5 : 0.6) * d, tp = 0.12 * d, z0 = -(h + tp) * sink;
        std::string why;
        auto make = [=](const ON_Plane& f) {
            return localLoop(f, {{{-W / 2, z0}, {W / 2, z0}}, {{W / 2, z0}, {W / 2, z0 + tp}}, {{W / 2, z0 + tp}, {-W / 2, z0 + tp}}, {{-W / 2, z0 + tp}, {-W / 2, z0}}});
        };
        if (auto b = sweepProfile(path, frames, up, constantUp, upVec, make, tol, why)) out.pieces.push_back(std::move(b));
        const double P = s.pitch > 0 ? s.pitch : (s.motif == Motif::EggDart ? 0.9 : 0.75) * d;
        const auto at = stations(P);
        const double zt = z0 + tp;
        for (size_t i = 0; i < at.size(); ++i) {
            const ON_Plane f = frames.at(at[i]);
            if (s.motif == Motif::Dentil) {
                if (auto b = boxBrepFrom(f, -0.3 * out.pitch, 0.3 * out.pitch, -W / 2, W / 2, zt - tp * 0.5, zt + h)) out.pieces.push_back(std::move(b));
                continue;
            }
            // An egg: an ellipsoid half sunk in the strip.
            if (auto egg = sphereBrep(ON_3dPoint::Origin, 1)) {
                const ON_Xform S = ON_Xform::DiagonalTransformation(0.34 * out.pitch, 0.36 * W, h);
                const ON_Xform T = frameXf(f) * ON_Xform::TranslationTransformation(0, 0, zt) * S;
                if (auto e = transformed(*egg, T)) out.pieces.push_back(std::move(e));
            }
            // A dart between this egg and the next: a thin four-sided point.
            if (!closed && i + 1 == at.size()) continue;
            const ON_Plane g = frames.at(std::fmod(at[i] + out.pitch / 2, L));
            ON_Polyline rh;
            const double dx = 0.07 * out.pitch, dy = 0.42 * W;
            rh.Append(g.PointAt(dx, 0, zt)), rh.Append(g.PointAt(0, dy, zt)), rh.Append(g.PointAt(-dx, 0, zt)), rh.Append(g.PointAt(0, -dy, zt));
            rh.Append(rh[0]);
            ON_PolylineCurve rc(rh);
            std::string w2;
            if (auto dart = extrudeCurveToPoint(rc, g.PointAt(0, -0.15 * dy, zt + 0.7 * h), true, tol, w2)) out.pieces.push_back(std::move(dart));
        }
        if (out.why.empty()) out.why = why;
        break;
    }
    case Motif::Object: {
        if (!object || object->empty()) return fail(out, "No object to repeat.");
        ON_BoundingBox bb;
        for (const auto& g : *object)
            if (g) {
                ON_BoundingBox b;
                if (g->GetTightBoundingBox(b)) bb.Union(b);
            }
        if (!bb.IsValid()) return fail(out, "The object has no size.");
        const ON_3dVector ext = bb.m_max - bb.m_min;
        const double k = s.size > 0 && std::max(ext.x, ext.y) > 0 ? s.size / std::max(ext.x, ext.y) : 1;
        const ON_3dPoint o(0.5 * (bb.m_min.x + bb.m_max.x), 0.5 * (bb.m_min.y + bb.m_max.y), bb.m_min.z);
        const double own = std::max(ext.x * k, 1e-9) * 1.15;
        const ON_Xform toOrigin = ON_Xform::TranslationTransformation(-o.x, -o.y, -o.z - ext.z * sink);
        const ON_Xform sc = ON_Xform::DiagonalTransformation(k, k, k);
        for (double len : stations(s.pitch > 0 ? s.pitch : own)) {
            const ON_Xform xf = frameXf(frames.at(len)) * sc * toOrigin;
            for (const auto& g : *object)
                if (g)
                    if (auto c = transformed(*g, xf)) out.pieces.push_back(std::move(c));
        }
        break;
    }
    }
    if (out.pieces.empty() && out.why.empty()) out.why = "Nothing could be made along the curve.";
    return out;
}

// ================================================================ Dome

namespace {
const std::vector<const char*>& domeNames()
{
    static const std::vector<const char*> n{"Round", "Low", "Pointed", "Onion", "Pick"};
    return n;
}

// The plane's 2D polygon of a closed curve (256 points).
std::vector<ON_2dPoint> flatPolygon(const ON_Curve& c, const ON_Plane& pl)
{
    std::vector<ON_2dPoint> out;
    const int n = 256;
    for (int i = 0; i < n; ++i) {
        double s = 0, t = 0;
        pl.ClosestPointTo(c.PointAt(c.Domain().ParameterAt(double(i) / n)), &s, &t);
        out.emplace_back(s, t);
    }
    return out;
}

double polygonArea(const std::vector<ON_2dPoint>& p, ON_2dPoint* centroid = nullptr)
{
    double a = 0, cx = 0, cy = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_2dPoint& q = p[i];
        const ON_2dPoint& r = p[(i + 1) % p.size()];
        const double k = q.x * r.y - r.x * q.y;
        a += k, cx += (q.x + r.x) * k, cy += (q.y + r.y) * k;
    }
    a *= 0.5;
    if (centroid && std::abs(a) > 1e-300) *centroid = ON_2dPoint(cx / (6 * a), cy / (6 * a));
    return a;
}

// The profile from the base (s 1, z 0) to the top (s 0, z 1): s the share of the way out to the base, z of the height.
// As a 3D NURBS curve (x = s, y = z), rational for the arcs.
std::unique_ptr<ON_NurbsCurve> domeProfileCurve(DomeProfile p, double R, double H, const ON_Curve* pick, const ON_3dVector& up, double tol,
                                                std::string& why)
{
    auto arc3 = [](Q a, Q m, Q b, double w) {
        auto c = std::make_unique<ON_NurbsCurve>(3, true, 3, 3);
        c->SetCV(0, ON_4dPoint(a.x, a.y, 0, 1));
        c->SetCV(1, ON_4dPoint(m.x * w, m.y * w, 0, w));
        c->SetCV(2, ON_4dPoint(b.x, b.y, 0, 1));
        c->MakeClampedUniformKnotVector();
        return c;
    };
    switch (p) {
    case DomeProfile::Round: return arc3({1, 0}, {1, 1}, {0, 1}, std::sqrt(0.5));
    case DomeProfile::Low: {
        // A circle through the base and the top, level at the top.
        const double rho = (R * R + H * H) / (2 * H);
        const double mx = R - (rho - H) * H / R;
        const double cosT = (rho - H) / rho;
        return arc3({1, 0}, {mx / R, 1}, {0, 1}, std::sqrt(std::max(0.0, (1 + cosT) / 2)));
    }
    case DomeProfile::Pointed: {
        // An arc from the base up to the top that meets the axis at an angle: the point. Upright at the base (its centre on
        // the base line, the Gothic arc) when the dome is tall enough for that to make a clear point; a dome as high as
        // it is wide, or lower, has no point that way (its centre on the axis: a hemisphere; card 58E: Pointed looked
        // round at the architecture scale's rise 0.5), so then the arc leaves the top at least half as steeply as the
        // straight line to the base, and leans in a little at the base.
        const double tanUpright = H > R ? (H * H - R * R) / (2 * R * H) : 0;
        const double tanB = std::max(tanUpright, 0.5 * H / R);
        const double b = std::atan(tanB), sb = std::sin(b), cb = std::cos(b);
        const double rho = (R * R + H * H) / (2 * (H * cb - R * sb));
        const ON_2dPoint C(-rho * sb, H - rho * cb), A(R, 0), T(0, H);
        // The middle point: where the tangents at the base and the top meet.
        const ON_2dVector ta(-(A.y - C.y), A.x - C.x), tt(cb, -sb);  // along the arc at A (upward), at T (outward)
        const double den = ta.x * tt.y - ta.y * tt.x;
        const double s = std::abs(den) > 1e-12 ? ((T.x - A.x) * tt.y - (T.y - A.y) * tt.x) / den : 0;
        const ON_2dPoint M(A.x + s * ta.x, A.y + s * ta.y);
        const double cosT = ((A.x - C.x) * (T.x - C.x) + (A.y - C.y) * (T.y - C.y)) / (rho * rho);
        return arc3({1, 0}, {M.x / R, M.y / H}, {0, 1}, std::sqrt(std::max(0.0, (1 + cosT) / 2)));
    }
    case DomeProfile::Onion: {
        const double cv[][2] = {{1, 0}, {1, 0.12}, {1.22, 0.35}, {1.12, 0.6}, {0.45, 0.78}, {0.08, 0.9}, {0, 1}};
        std::vector<ON_3dPoint> pts;
        for (const auto& q : cv) pts.emplace_back(q[0], q[1], 0);
        return nurbsThrough(pts, 4);
    }
    case DomeProfile::Pick: {
        if (!pick) return why = "No profile curve.", nullptr;
        ON_NurbsCurve nc;
        if (!pick->GetNurbForm(nc)) return why = "The profile cannot be read.", nullptr;
        ON_Plane pl;
        if (!pick->IsPlanar(&pl, tol)) pl = ON_Plane(nc.PointAtStart(), ON_3dVector::XAxis, ON_3dVector::ZAxis);
        // Its up: the plane's axis nearest `up`; across: the other.
        ON_3dVector py = std::abs(pl.yaxis * up) >= std::abs(pl.xaxis * up) ? pl.yaxis : pl.xaxis;
        if (py * up < 0) py = -py;
        ON_3dVector px = ON_CrossProduct(py, pl.zaxis);
        const ON_3dPoint a = nc.PointAtStart(), b = nc.PointAtEnd();
        if ((a - pl.origin) * py > (b - pl.origin) * py) nc.Reverse();
        const ON_3dPoint base = nc.PointAtStart(), top = nc.PointAtEnd();
        const double xb = (base - pl.origin) * px, xt = (top - pl.origin) * px, yb = (base - pl.origin) * py, yt = (top - pl.origin) * py;
        if (std::abs(xb - xt) < 1e-12 || std::abs(yt - yb) < 1e-12) return why = "The profile must run out from the top and down to the base.", nullptr;
        auto c = std::make_unique<ON_NurbsCurve>(nc);
        for (int i = 0; i < c->CVCount(); ++i) {
            ON_4dPoint h;
            c->GetCV(i, h);
            const double w = h.w != 0 ? h.w : 1;
            const ON_3dPoint q(h.x / w, h.y / w, h.z / w);
            const double sx = ((q - pl.origin) * px - xt) / (xb - xt), sz = ((q - pl.origin) * py - yb) / (yt - yb);
            if (c->IsRational()) c->SetCV(i, ON_4dPoint(sx * w, sz * w, 0, w));
            else c->SetCV(i, ON_3dPoint(sx, sz, 0));
        }
        return c;
    }
    }
    return nullptr;
}

// The dome surface: every ring the base scaled about `c` by s and lifted by z H (exact: a tensor product).
std::unique_ptr<ON_Brep> domeSurface(const ON_NurbsCurve& base, const ON_NurbsCurve& prof, const ON_3dPoint& c, const ON_3dVector& n, double H)
{
    const bool rational = base.IsRational() || prof.IsRational();
    auto srf = std::make_unique<ON_NurbsSurface>(3, rational, base.Order(), prof.Order(), base.CVCount(), prof.CVCount());
    for (int i = 0; i < base.KnotCount(); ++i) srf->SetKnot(0, i, base.Knot(i));
    for (int j = 0; j < prof.KnotCount(); ++j) srf->SetKnot(1, j, prof.Knot(j));
    for (int i = 0; i < base.CVCount(); ++i) {
        ON_4dPoint hb;
        base.GetCV(i, hb);
        const double wb = base.IsRational() ? hb.w : 1;
        const ON_3dPoint B = base.IsRational() ? ON_3dPoint(hb.x / wb, hb.y / wb, hb.z / wb) : ON_3dPoint(hb.x, hb.y, hb.z);
        for (int j = 0; j < prof.CVCount(); ++j) {
            ON_4dPoint hp;
            prof.GetCV(j, hp);
            const double wp = prof.IsRational() ? hp.w : 1;
            const double sx = prof.IsRational() ? hp.x / wp : hp.x, sz = prof.IsRational() ? hp.y / wp : hp.y;
            const ON_3dPoint E = c + sx * (B - c) + (sz * H) * n;
            const double w = wb * wp;
            if (rational) srf->SetCV(i, j, ON_4dPoint(E.x * w, E.y * w, E.z * w, w));
            else srf->SetCV(i, j, E);
        }
    }
    auto b = std::make_unique<ON_Brep>();
    ON_NurbsSurface* raw = srf.release();
    if (!b->Create(raw)) {
        delete raw;
        return nullptr;
    }
    return b;
}
}  // namespace

const char* domeProfileName(DomeProfile p) { return domeNames()[size_t(p)]; }
std::optional<DomeProfile> domeProfileNamed(const std::string& text)
{
    const std::string t = lowerText(text);
    if (t == "gothic" || t == "ogival") return DomeProfile::Pointed;
    if (t == "saucer" || t == "segmental" || t == "flat") return DomeProfile::Low;
    if (t == "half" || t == "hemisphere") return DomeProfile::Round;
    const int i = namedIndex(text, domeNames());
    if (i < 0) return std::nullopt;
    return DomeProfile(i);
}

double domeSpan(const ON_Curve& base, const ON_Plane& plane, double)
{
    // The area by Green's theorem, Gauss-Legendre on each span (exact enough for arcs and NURBS).
    static const double gx[5] = {-0.9061798459386640, -0.5384693101056831, 0, 0.5384693101056831, 0.9061798459386640};
    static const double gw[5] = {0.2369268850561891, 0.4786286704993665, 0.5688888888888889, 0.4786286704993665, 0.2369268850561891};
    const int spans = base.SpanCount();
    std::vector<double> sv(size_t(std::max(1, spans) + 1));
    if (spans < 1 || !base.GetSpanVector(sv.data())) sv = {base.Domain().Min(), base.Domain().Max()};
    double a = 0;
    for (size_t i = 0; i + 1 < sv.size(); ++i) {
        const double t0 = sv[i], t1 = sv[i + 1];
        if (!(t1 > t0)) continue;
        // Each span in eight pieces (a span of an arc turns up to a quarter round).
        for (int q = 0; q < 8; ++q) {
            const double a0 = t0 + (t1 - t0) * q / 8, a1 = t0 + (t1 - t0) * (q + 1) / 8;
            for (int g = 0; g < 5; ++g) {
                const double t = 0.5 * (a0 + a1) + 0.5 * (a1 - a0) * gx[g];
                ON_3dPoint p;
                ON_3dVector d;
                if (!base.Ev1Der(t, p, d)) continue;
                const ON_3dVector v = p - plane.origin;
                const double x = v * plane.xaxis, y = v * plane.yaxis, dx = d * plane.xaxis, dy = d * plane.yaxis;
                a += 0.5 * (x * dy - y * dx) * gw[g] * 0.5 * (a1 - a0);
            }
        }
    }
    const double per = arcLength(base, base.Domain().Min(), base.Domain().Max());
    return per > 0 ? 4 * std::abs(a) / per : 0;
}

DomeResult dome(const ON_Curve& base, const ON_3dVector& up, const DomeSettings& s, const ON_Curve* profile)
{
    DomeResult out;
    const double tol = std::max(s.tol, 1e-9);
    ON_Plane pl;
    if (!base.IsClosed() || !base.IsPlanar(&pl, tol)) return fail(out, "The base must be a closed planar curve.");
    ON_3dVector n = pl.zaxis;
    if (n * up < 0) n = -n;
    if (s.flip) n = -n;
    const auto poly = flatPolygon(base, pl);
    ON_2dPoint c2;
    polygonArea(poly, &c2);
    const ON_3dPoint c = pl.PointAt(c2.x, c2.y);
    // Every ring is the base scaled about c: it stays a simple ring only when each ray from c meets the base once.
    {
        double sign = 0;
        for (size_t i = 0; i < poly.size(); ++i) {
            const ON_2dVector a = poly[i] - c2, b = poly[(i + 1) % poly.size()] - c2;
            const double k = a.x * b.y - a.y * b.x;
            if (std::abs(k) < 1e-15) continue;
            if (sign == 0) sign = k;
            else if (sign * k < 0) out.starShaped = false;
        }
    }
    out.span = domeSpan(base, pl, tol);
    out.height = s.height > 0 ? s.height : s.rise * out.span;
    if (!(out.height > 0) || !(out.span > 0)) return fail(out, "The dome needs a height above 0.");
    std::string why;
    const double R = out.span / 2;
    auto prof = domeProfileCurve(s.profile, R, out.height, profile, n, tol, why);
    if (!prof) return fail(out, why);
    ON_NurbsCurve nb;
    if (!base.GetNurbForm(nb)) return fail(out, "The base cannot be read.");
    auto outer = domeSurface(nb, *prof, c, n, out.height);
    if (!outer) return fail(out, "The dome surface could not be made.");
    std::vector<std::unique_ptr<ON_Brep>> parts;
    parts.push_back(std::move(outer));
    if (s.shell > 0 && s.shell < std::min(R, out.height) * 0.9) {
        // A shell: the base offset inwards by the wall, a dome on it one wall lower, a flat ring between.
        const OffsetSide side = offsetSideOf(base, pl, c);
        OffsetResult off = offsetCurve(base, pl, side.side * s.shell, OffsetCorner::Round, tol);
        std::unique_ptr<ON_Curve> inner;
        double best = 0;
        for (auto& oc : off.curves) {
            double len = 0;
            if (!oc || !oc->IsClosed()) continue;
            len = arcLength(*oc, oc->Domain().Min(), oc->Domain().Max());
            if (len > best) best = len, inner = std::move(oc);
        }
        ON_NurbsCurve ni;
        if (inner && inner->GetNurbForm(ni)) {
            auto innerProf = domeProfileCurve(s.profile, R - s.shell, out.height - s.shell, profile, n, tol, why);
            if (innerProf)
                if (auto in = domeSurface(ni, *innerProf, c, n, out.height - s.shell)) parts.push_back(std::move(in));
            PlanarSurfaces ring = planarSurfaces({&base, inner.get()}, n, tol);
            for (auto& r : ring.breps) parts.push_back(std::move(r));
        } else {
            out.why = "The wall is too thick for this base: a solid dome instead.";
        }
    }
    if (parts.size() == 1) {
        PlanarSurfaces floor = planarSurfaces({&base}, n, tol);
        for (auto& r : floor.breps) parts.push_back(std::move(r));
    }
    std::vector<const ON_Brep*> ptrs;
    for (const auto& p : parts) ptrs.push_back(p.get());
    JoinBrepsResult j = joinBreps(ptrs, tol * 10);
    if (j.breps.size() == 1 && j.breps.front()->IsSolid()) {
        out.brep = std::move(j.breps.front());
    } else {
        out.brep = std::move(parts.front());
        if (out.why.empty()) out.why = "The dome could not be closed into a solid: the surface alone.";
    }
    return out;
}

// ================================================================ Hinge

std::optional<HingeAxis> hingeAxis(const std::vector<ON_3dPoint>& a, const std::vector<ON_3dPoint>& b, const ON_Plane& cplane)
{
    if (a.empty() || b.empty()) return std::nullopt;
    ON_BoundingBox box;
    for (const auto& p : a) box.Set(p, true);
    for (const auto& p : b) box.Set(p, true);
    const double diag = box.Diagonal().Length();
    auto nearest = [](const ON_3dPoint& p, const std::vector<ON_3dPoint>& set) {
        double d = ON_DBL_MAX;
        for (const auto& q : set) d = std::min(d, (p - q).LengthSquared());
        return std::sqrt(d);
    };
    std::vector<double> da(a.size()), db(b.size());
    double dmin = ON_DBL_MAX;
    for (size_t i = 0; i < a.size(); ++i) dmin = std::min(dmin, da[i] = nearest(a[i], b));
    for (size_t i = 0; i < b.size(); ++i) db[i] = nearest(b[i], a);
    const double band = dmin * 0.5 + 0.01 * diag;
    std::vector<ON_3dPoint> na, nb, all;
    for (size_t i = 0; i < a.size(); ++i)
        if (da[i] <= dmin + band) na.push_back(a[i]), all.push_back(a[i]);
    for (size_t i = 0; i < b.size(); ++i)
        if (db[i] <= dmin + band) nb.push_back(b[i]), all.push_back(b[i]);
    if (na.empty() || nb.empty()) return std::nullopt;
    auto mean = [](const std::vector<ON_3dPoint>& v) {
        ON_3dVector s(0, 0, 0);
        for (const auto& p : v) s += ON_3dVector(p);
        return ON_3dPoint(s / double(v.size()));
    };
    const ON_3dPoint ca = mean(na), cb = mean(nb);
    ON_3dVector across = cb - ca;
    ON_Line line;
    double off = 0;
    if (all.size() < 2 || !fitLine(all, line, off)) return std::nullopt;
    ON_3dVector D = line.Direction();
    if (!D.Unitize()) return std::nullopt;
    across = across - (across * D) * D;
    if (!across.Unitize()) {
        // Touching: across from one part's middle to the other's.
        across = mean(b) - mean(a);
        across = across - (across * D) * D;
        if (!across.Unitize()) across = squareTo(D);
    }
    // The stretch's other way (square to the axis and to the gap): put the axis at its edge, on top or at the back.
    ON_3dVector Q = ON_CrossProduct(D, across);
    Q.Unitize();
    const ON_3dVector want = std::abs(Q * cplane.zaxis) > 0.3 ? cplane.zaxis : cplane.yaxis;
    if (Q * want < 0) Q = -Q;
    const ON_3dPoint mid = ON_3dPoint(0.5 * (ON_3dVector(ca) + ON_3dVector(cb)));
    double qmax = -ON_DBL_MAX, tmin = ON_DBL_MAX, tmax = -ON_DBL_MAX;
    for (const auto& p : all) {
        qmax = std::max(qmax, (p - mid) * Q);
        tmin = std::min(tmin, (p - mid) * D), tmax = std::max(tmax, (p - mid) * D);
    }
    const ON_3dPoint at = mid + Q * qmax;
    HingeAxis h;
    h.line = ON_Line(at + D * tmin, at + D * tmax);
    h.across = across;
    h.out = Q;
    return h;
}

HingeResult hinge(const ON_Line& axis, const HingeParts& parts, const HingeSettings& s)
{
    HingeResult out;
    out.axis = axis;
    const double tol = std::max(s.tol, 1e-9);
    const double L = axis.Length();
    ON_3dVector D = axis.Direction();
    if (!(L > 0) || !D.Unitize()) return fail(out, "The hinge axis has no length.");
    const double R = s.knuckle / 2, rb = s.pin / 2 + s.play, rp = s.pin / 2;
    if (!(R > rb * 1.1)) return fail(out, "The knuckle must be wider than the pin and its play.");
    const int k = std::max(3, s.knuckles % 2 ? s.knuckles : s.knuckles + 1);
    // Hinges along the axis: one over all of it, or several of `length` spread evenly.
    // Kept in from the axis's ends a little, so no knuckle's end lies in a part's end face.
    const double m = std::min(0.2 * L, s.gap + 0.1 * s.knuckle), U = L - 2 * m;
    std::vector<std::pair<double, double>> sets;
    if (s.length <= 0 || s.length >= U * 0.95) {
        sets.push_back({m, L - m});
    } else {
        int n = s.sets > 0 ? s.sets : std::max(2, int(std::lround(L / (7.5 * s.length))));  // a door: three 120 mm hinges on 2.4 m
        n = std::max(1, std::min(n, int(U / s.length)));
        for (int j = 0; j < n; ++j) {
            const double c = n == 1 ? L / 2 : m + s.length / 2 + (U - s.length) * j / (n - 1);
            sets.push_back({c - s.length / 2, c + s.length / 2});
        }
    }
    out.sets = int(sets.size());
    auto dirOf = [&](ON_3dVector v) {
        v = v - (v * D) * D;
        return unitOr(v, squareTo(D));
    };
    const ON_3dVector dirA = dirOf(parts.dirA), dirB = dirOf(parts.dirB);
    const double reachA = std::max(parts.reachA, 1.2 * R), reachB = std::max(parts.reachB, 1.2 * R);
    const double h = 0.3 * s.knuckle;  // half the leaf's thickness
    const double alpha = std::asin(std::min(0.95, h / R));
    // One knuckle with its leaf, bored: a profile square to the axis, extruded along it.
    auto knuckle = [&](double a, double b, const ON_3dVector& dir, double reach, bool bored) -> std::unique_ptr<ON_Brep> {
        const ON_3dPoint o = axis.PointAt(a / L);
        const ON_3dVector y = ON_CrossProduct(D, dir);
        const ON_Plane f(o, dir, y);
        ON_PolyCurve outer;
        ON_Circle circ(f, R);
        outer.Append(new ON_ArcCurve(ON_Arc(circ, ON_Interval(alpha, 2 * ON_PI - alpha))));
        const ON_3dPoint p0 = f.PointAt(R * std::cos(alpha), -h), p1 = f.PointAt(reach, -h), p2 = f.PointAt(reach, h),
                         p3 = f.PointAt(R * std::cos(alpha), h);
        outer.Append(new ON_LineCurve(p0, p1));
        outer.Append(new ON_LineCurve(p1, p2));
        outer.Append(new ON_LineCurve(p2, p3));
        ON_ArcCurve bore(ON_Circle(f, rb));
        std::vector<const ON_Curve*> loops{&outer};
        if (bored) loops.push_back(&bore);
        PlanarSurfaces face = planarSurfaces(loops, D, tol);
        if (face.breps.empty()) return nullptr;
        return extrudeBrep(*face.breps.front(), D * (b - a), tol);
    };
    for (const auto& [t0, t1] : sets) {
        const double len = t1 - t0;
        const double kl = (len - (k - 1) * s.gap) / k;
        if (!(kl > s.gap)) {
            out.why = "The hinge is too short for " + std::to_string(k) + " knuckles and their gaps.";
            continue;
        }
        for (int i = 0; i < k; ++i) {
            const double a = t0 + i * (kl + s.gap), b = a + kl;
            const bool first = i % 2 == 0;
            auto kn = knuckle(a, b, first ? dirA : dirB, first ? reachA : reachB, true);
            auto blank = knuckle(a, b, first ? dirA : dirB, first ? reachA : reachB, false);
            if (kn && blank) {
                (first ? out.knucklesA : out.knucklesB).push_back(std::move(kn));
                (first ? out.blanksA : out.blanksB).push_back(std::move(blank));
            }
            // The other part keeps clear of this knuckle (round it and half a gap past each end).
            const double ca = std::max(t0 - s.gap, a - s.gap / 2), cb = std::min(t1 + s.gap, b + s.gap / 2);
            if (auto sl = cylinderBrep(axis.PointAt(ca / L), D, R + s.play, cb - ca)) (first ? out.sleevesB : out.sleevesA).push_back(std::move(sl));
        }
        if (auto bore = cylinderBrep(axis.PointAt((t0 - s.gap) / L), D, rb, len + 2 * s.gap)) out.bores.push_back(std::move(bore));
        if (auto pin = cylinderBrep(axis.PointAt(t0 / L), D, rp, len)) out.pins.push_back(std::move(pin));
    }
    if (out.knucklesA.empty() && out.why.empty()) out.why = "No knuckle could be made.";
    // Which way the second part opens: away from the first.
    {
        ON_Xform r;
        r.Rotation(0.1, D, axis.from);
        ON_3dPoint m = parts.midB;
        m.Transform(r);
        out.openSign = m.DistanceTo(parts.midA) >= parts.midB.DistanceTo(parts.midA) ? 1 : -1;
        out.open.Rotation(out.openSign * s.open * ON_PI / 180, D, axis.from);
    }
    return out;
}

}  // namespace dn::scaletools
