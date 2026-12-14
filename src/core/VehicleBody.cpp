// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67B (docs/commands/batch67_vehicles.md "67B"): from the package to clean body surfaces (Vehicle.h buildBody).
//
// The method, the same for every family:
//   1. Profiles from the package's numbers: the side (the underside and the top line along x: bumpers' lips, bonnet,
//      windscreen, roof, rear glass, deck), the plan (the half width, its corners rounded at the nose and the tail) and
//      the belt (the shoulder's feature line). A family gives its own (a car's three boxes, a bus's soft box, a
//      fuselage's round sections, a hull's stations, a wing's sections).
//   2. Sections: at stations along x (more where the profiles turn: the windscreen's foot, the roof's ends, the axles),
//      half a ring from the bottom centre up the side to the top centre; feature lines (the shoulder, a hull's chine and
//      sheer, a box's corners, a wing's trailing edge) as two section points close together: tightened edges.
//   3. The cage: each half section mirrored across the centre plane (built half, mirrored), the rings joined into a
//      control net closed round and ended at a point at the nose and the tail; a SubD made of that net
//      (core/SubD.h subdFromMesh) carries the reflect symmetry (core/SubDSymmetry.h), so moving a cage point keeps the
//      two halves together.
//   4. To NURBS: the cage's regular net is a uniform cubic B-spline net (what Catmull-Clark subdivision gives on regular
//      quads), so the surface is one NURBS surface whose control points are the cage: periodic round (curvature
//      continuous across the centre plane), clamped along x with a pole at each end (tangent continuous there). The
//      control points are then moved a few times so the surface runs through the section points (each by what the
//      surface misses at its Greville point).
//   5. The package's wheels show: wheel arches cut out of the body round each axle (core/Boolean.h); the glass is the
//      body surface's own patches over the glass envelope, lifted a hair; panel lines (doors, bonnet, boot, tailgate)
//      are iso-curves of the body surface, so they lie on it; with GapCut=1 they are cut in as grooves of the gap's width
//      and depth (core/HardSurface.h cutGroove, card 34D's parting lines).
// Everything is made from the package's numbers, so the Vehicle command's history makes it again when a value changes
// (a section's value: Shoulder=, PlanRound=, Crown=, Tumblehome=, Belt=, ... or the wheelbase).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <map>

#include <chrono>
#include <functional>

#include "core/Boolean.h"
#include "core/HardSurface.h"
#include "core/Interrupt.h"
#include "core/PointsFromObjects.h"
#include "core/SubD.h"
#include "core/SubDSymmetry.h"
#include "core/Vehicle.h"
#include "core/VehicleAnatomy.h"

namespace dn::vehicle {

namespace {

using P = ON_3dPoint;
using V = ON_3dVector;
constexpr double kPi = 3.14159265358979323846;
double rad(double deg) { return deg * kPi / 180.0; }

std::string fmtd(double v, int d = 2)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", d, v);
    return buf;
}

// A piecewise-linear table of a value along x.
struct Table {
    std::vector<std::pair<double, double>> pts;
    Table() = default;
    Table(std::initializer_list<std::pair<double, double>> l) : pts(l) { sortIt(); }
    void sortIt() { std::stable_sort(pts.begin(), pts.end(), [](auto& a, auto& b) { return a.first < b.first; }); }
    double at(double x) const
    {
        if (pts.empty()) return 0;
        if (x <= pts.front().first) return pts.front().second;
        if (x >= pts.back().first) return pts.back().second;
        for (size_t i = 1; i < pts.size(); ++i)
            if (x <= pts[i].first) {
                const auto& a = pts[i - 1];
                const auto& b = pts[i];
                const double t = b.first > a.first ? (x - a.first) / (b.first - a.first) : 1.0;
                return a.second + t * (b.second - a.second);
            }
        return pts.back().second;
    }
};

double smooth01(double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

// The half width at x with the plan's corners rounded by radius r at the nose and at the tail (and `endShare` of the
// half width left at the very end).
double planHalf(double x, double tail, double nose, double half, double rNose, double rTail)
{
    double h = half;
    auto corner = [&](double d, double r) {
        if (r <= 0 || d <= 0) return half;
        d = std::min(d, r);
        return half - r + std::sqrt(std::max(0.0, r * r - d * d)) * 0.55 + r * 0.45 * (1 - d / r);
    };
    if (x > nose - rNose) h = std::min(h, corner(x - (nose - rNose), rNose));
    if (x < tail + rTail) h = std::min(h, corner((tail + rTail) - x, rTail));
    return std::max(h, half * 0.35);
}

// ---------------------------------------------------------------- the skin: rings -> cage -> NURBS

// Rings along the body: each a half section (y >= 0) from the bottom centre round to the top centre (both on y 0).
struct Ring {
    double x = 0;
    std::vector<ON_2dPoint> half;  // (y, z)
};

// A full ring in 3-D from a half one: up the +y side, then down the -y side.
std::vector<P> fullRing(const Ring& r)
{
    std::vector<P> out;
    const int H = int(r.half.size()) - 1;
    for (int j = 0; j <= H; ++j) out.emplace_back(r.x, r.half[size_t(j)].x, r.half[size_t(j)].y);
    for (int j = H - 1; j >= 1; --j) out.emplace_back(r.x, -r.half[size_t(j)].x, r.half[size_t(j)].y);
    return out;
}

// A ring scaled about its own middle (y 0, z between its bottom and top) by sy across and sz up.
Ring scaled(Ring r, double sy, double sz, double x)
{
    const double zc = (r.half.front().y + r.half.back().y) / 2;
    for (auto& q : r.half) q = ON_2dPoint(q.x * sy, zc + (q.y - zc) * sz);
    r.x = x;
    return r;
}

struct Skin {
    std::unique_ptr<ON_NurbsSurface> srf;
    std::unique_ptr<ON_SubD> cage;
    std::vector<double> rowX, rowU;  // the interior rows' x and their Greville u (x -> u)
    int M = 0, H = 0;                // ring size, half ring's last index
    // x -> u; past the end rows (x beyond the body's ends) the u between the end row and its pole.
    double uOfX(double x) const
    {
        if (rowX.empty()) return 0;
        if (x < rowX.front() - 0.5) return srf ? srf->Domain(0).ParameterAt(0.02) : rowU.front();
        if (x > rowX.back() + 0.5) return srf ? srf->Domain(0).ParameterAt(0.98) : rowU.back();
        if (x <= rowX.front()) return rowU.front();
        if (x >= rowX.back()) return rowU.back();
        for (size_t i = 1; i < rowX.size(); ++i)
            if (x <= rowX[i]) {
                const double t = rowX[i] > rowX[i - 1] ? (x - rowX[i - 1]) / (rowX[i] - rowX[i - 1]) : 1.0;
                return rowU[i - 1] + t * (rowU[i] - rowU[i - 1]);
            }
        return rowU.back();
    }
    // The v of half ring index j on the +y side (left) or the -y side (right).
    double vOf(int j, bool left) const
    {
        const int idx = left ? j : (M - j) % M;
        return double((idx - 1 + M) % M);
    }
};

// The general skin: rows of points (each a closed ring of M points), the first and last rows single points (poles).
// Generalised along any direction (wings run along y, fins along z): the rings are given in 3-D.
Skin skinOfRows(const std::vector<std::vector<P>>& rows, int fitIterations, const std::vector<double>& rowAlong)
{
    Skin sk;
    const int nu = int(rows.size());
    const int M = rows.empty() ? 0 : int(rows[1 % std::max(1, nu)].size());
    if (nu < 4 || M < 4) return sk;
    std::vector<std::vector<P>> target(static_cast<size_t>(nu));
    for (int i = 0; i < nu; ++i) {
        if (rows[size_t(i)].size() == 1) target[size_t(i)].assign(size_t(M), rows[size_t(i)][0]);
        else if (int(rows[size_t(i)].size()) == M) target[size_t(i)] = rows[size_t(i)];
        else return sk;
    }
    auto s = std::make_unique<ON_NurbsSurface>(3, false, 4, 4, nu, M + 3);
    ON_MakeClampedUniformKnotVector(4, nu, s->m_knot[0], 1.0);
    ON_MakePeriodicUniformKnotVector(4, M + 3, s->m_knot[1], 1.0);
    std::vector<std::vector<P>> cv = target;
    auto put = [&] {
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < M + 3; ++j) s->SetCV(i, j, cv[size_t(i)][size_t(j % M)]);
    };
    put();
    std::vector<double> gu(static_cast<size_t>(nu)), gv(static_cast<size_t>(M));
    for (int i = 0; i < nu; ++i) gu[size_t(i)] = s->GrevilleAbcissa(0, i);
    const ON_Interval dv = s->Domain(1);
    for (int j = 0; j < M; ++j) {
        double v = s->GrevilleAbcissa(1, j);
        while (v < dv[0]) v += dv.Length();
        while (v > dv[1]) v -= dv.Length();
        gv[size_t(j)] = v;
    }
    // The surface moved onto its section points: each control point by what the surface misses at its Greville point.
    for (int it = 0; it < fitIterations; ++it) {
        std::vector<std::vector<P>> next = cv;
        for (int i = 1; i < nu - 1; ++i) {
            // The rows next to a pole stay where they are: the end stays flat, so the pole is tangent continuous and the
            // body ends where the package does.
            if (rows[size_t(i)].size() == 1 || rows[size_t(i - 1)].size() == 1 || rows[size_t(i + 1)].size() == 1) continue;
            for (int j = 0; j < M; ++j) {
                const P q = s->PointAt(gu[size_t(i)], gv[size_t(j)]);
                next[size_t(i)][size_t(j)] = cv[size_t(i)][size_t(j)] + 0.9 * (target[size_t(i)][size_t(j)] - q);
            }
        }
        cv = std::move(next);
        put();
    }
    sk.M = M;
    sk.H = M / 2;
    for (int i = 1; i < nu - 1; ++i) {
        sk.rowX.push_back(rowAlong[size_t(i)]);
        sk.rowU.push_back(gu[size_t(i)]);
    }
    // The cage as a SubD: the control net (rings joined round and along, fans to the poles).
    {
        ON_Mesh m;
        std::vector<int> start(static_cast<size_t>(nu), -1);
        int nv = 0;
        for (int i = 0; i < nu; ++i) {
            start[size_t(i)] = nv;
            const bool pole = rows[size_t(i)].size() == 1;
            for (int j = 0; j < (pole ? 1 : M); ++j) {
                m.SetVertex(nv++, ON_3fPoint(cv[size_t(i)][size_t(j)]));
            }
        }
        int nf = 0;
        for (int i = 0; i + 1 < nu; ++i) {
            const bool pa = rows[size_t(i)].size() == 1, pb = rows[size_t(i + 1)].size() == 1;
            for (int j = 0; j < M; ++j) {
                const int j1 = (j + 1) % M;
                if (pa && pb) continue;
                if (pa) m.SetTriangle(nf++, start[size_t(i)], start[size_t(i + 1)] + j1, start[size_t(i + 1)] + j);
                else if (pb) m.SetTriangle(nf++, start[size_t(i)] + j, start[size_t(i)] + j1, start[size_t(i + 1)]);
                else m.SetQuad(nf++, start[size_t(i)] + j, start[size_t(i)] + j1, start[size_t(i + 1)] + j1, start[size_t(i + 1)] + j);
            }
        }
        std::string why;
        sk.cage = dn::subdFromMesh(m, false, &why);
        if (sk.cage) dn::setSubDSymmetry(*sk.cage, ON_Symmetry::CreateReflectSymmetry(ON_PlaneEquation(0, 1, 0, 0), ON_Symmetry::Coordinates::Object));
    }
    sk.srf = std::move(s);
    return sk;
}

// Rings along x with a pole at each end; the poles at the end rings' middles (or where given).
Skin skinAlongX(const std::vector<Ring>& rings, const P& tailPole, const P& nosePole, int fit = 2)
{
    std::vector<std::vector<P>> rows;
    std::vector<double> along;
    rows.push_back({tailPole});
    along.push_back(tailPole.x);
    for (const Ring& r : rings) {
        rows.push_back(fullRing(r));
        along.push_back(r.x);
    }
    rows.push_back({nosePole});
    along.push_back(nosePole.x);
    Skin s = skinOfRows(rows, fit, along);
    if (s.srf) s.H = int(rings.front().half.size()) - 1;
    return s;
}

int outwardOf(const ON_NurbsSurface& s, const P& inside);

// A closed solid of the surface (periodic round, poles at the ends), normals out.
std::unique_ptr<ON_Brep> solidOf(const ON_NurbsSurface& s)
{
    auto b = std::make_unique<ON_Brep>();
    ON_NurbsSurface* copy = new ON_NurbsSurface(s);
    // Card 67D (a 67B fault: the locomotive drew see-through): the surface itself turned round so its own normals point
    // out (not only the face marked reversed): the sections run round the body so the normals come out inward, and the
    // solid's orientation from its volume came out the wrong way on the long, flat-sided locomotive, which was then left
    // inside out. Which way is out is voted on the surface against a point inside it (the middle of its box).
    if (outwardOf(*copy, s.BoundingBox().Center()) < 0) copy->Reverse(1);
    if (!b->Create(copy)) {
        delete copy;
        return nullptr;
    }
    return b;
}

std::shared_ptr<const ON_Geometry> shared(std::unique_ptr<ON_Geometry> g)
{
    if (!g) return nullptr;
    if (auto* b = ON_Brep::Cast(g.get()); b && b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return std::shared_ptr<const ON_Geometry>(g.release());
}

void addPart(Package& p, std::unique_ptr<ON_Geometry> g, const std::string& role, const std::string& name, bool hidden = false)
{
    if (!g) {
        p.notes.push_back("the " + name + " could not be made");
        return;
    }
    Part part;
    part.geometry = shared(std::move(g));
    part.role = role;
    part.name = name;
    part.hidden = hidden;
    p.parts.push_back(std::move(part));
}

// The outward side of a closed surface: +1 when the surface's own normal points out.
int outwardOf(const ON_NurbsSurface& s, const P& inside)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    int votes = 0;
    for (double a : {0.3, 0.5, 0.7})
        for (double b : {0.1, 0.35, 0.6, 0.85}) {
            P pt;
            V n;
            if (!s.EvNormal(du.ParameterAt(a), dv.ParameterAt(b), pt, n)) continue;
            votes += (pt - inside) * n > 0 ? 1 : -1;
        }
    return votes >= 0 ? 1 : -1;
}

// A patch of the surface over u and v (v may run past the domain's end: it is taken round), lifted `lift` along the
// outward normal so it shows over the body.
std::unique_ptr<ON_NurbsSurface> patchOf(const ON_NurbsSurface& s, ON_Interval u, ON_Interval v, double lift, int out)
{
    const ON_Interval dv = s.Domain(1);
    if (!(u.Length() > 1e-6) || !(v.Length() > 1e-6)) return nullptr;
    while (v[0] < dv[0]) v.Set(v[0] + dv.Length(), v[1] + dv.Length());
    if (v[1] > dv[1]) return nullptr;  // across the seam: not used (the seam is at the bottom centre)
    auto p = std::make_unique<ON_NurbsSurface>(s);
    if (!p->Trim(0, u) || !p->Trim(1, v)) return nullptr;
    if (lift != 0) {
        const int nu = p->CVCount(0), nv = p->CVCount(1);
        std::vector<P> moved;
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j) {
                P pt;
                V n;
                const double gu = std::clamp(p->GrevilleAbcissa(0, i), p->Domain(0)[0], p->Domain(0)[1]);
                const double gv = std::clamp(p->GrevilleAbcissa(1, j), p->Domain(1)[0], p->Domain(1)[1]);
                P c;
                p->GetCV(i, j, c);
                if (p->EvNormal(gu, gv, pt, n)) c = c + n * (lift * out);
                moved.push_back(c);
            }
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j) p->SetCV(i, j, moved[size_t(i * nv + j)]);
    }
    return p;
}

std::unique_ptr<ON_Brep> brepOfSurface(std::unique_ptr<ON_NurbsSurface> s)
{
    if (!s) return nullptr;
    auto b = std::make_unique<ON_Brep>();
    ON_NurbsSurface* raw = s.release();
    if (!b->Create(raw)) {
        delete raw;
        return nullptr;
    }
    return b;
}

// An iso-curve of the surface: u constant from v0 to v1 (dir 1), or v constant from u0 to u1 (dir 0), lifted.
std::unique_ptr<ON_Curve> isoOf(const ON_NurbsSurface& s, int dir, double c, ON_Interval range, double lift, int out)
{
    // dir 1: the curve runs along v at u = c; dir 0: along u at v = c.
    const ON_Interval dv = s.Domain(1);
    if (dir == 1)
        while (range[0] < dv[0]) range.Set(range[0] + dv.Length(), range[1] + dv.Length());
    if (dir == 0)
        while (c < dv[0]) c += dv.Length();
    if (!(range.Length() > 1e-6)) return nullptr;
    const int n = 48;  // card 67F: denser, so the line stays on curved greenhouse corners
    ON_3dPointArray pts;
    for (int k = 0; k <= n; ++k) {
        const double t = range.ParameterAt(double(k) / n);
        const double u = dir == 1 ? c : t, v = dir == 1 ? t : c;
        double vv = v;
        while (vv > dv[1]) vv -= dv.Length();
        P pt;
        V nn;
        if (!s.EvNormal(u, vv, pt, nn)) {
            pt = s.PointAt(u, vv);
            nn = V(0, 0, 0);
        }
        pts.Append(pt + nn * (lift * out));
    }
    // Card 67F: through the samples (a polyline of 48 spans): a spline with them as control points cut inside the
    // greenhouse's tight corners by a centimetre.
    auto crv = std::make_unique<ON_PolylineCurve>(pts);
    if (!crv->IsValid()) return nullptr;
    return crv;
}

// ---------------------------------------------------------------- sections

// A car's half section: bottom zb, belt zl (the shoulder's feature line), top zt (the centre's top); half width hw at
// its widest, `shoulder` (how far the side's widest is outside the belt), `lean` (the glass's tumblehome), `g` (0 over
// the bonnet and the deck, 1 in the glasshouse), `crown` the top's crown.
// Card 67D: `facet` (-1..1) the section's character: towards 1 flat sides and a flat top meeting in tight corners (the
// wedge, hard-edge languages), towards -1 a rounder, fuller section with a soft shoulder (biodesign, streamline);
// `bulge` raises the top's centre (a power bulge on the bonnet).
Ring carSection(double x, double zb, double zl, double zt, double hw, double shoulder, double lean, double g, double crown, double facet = 0,
                double bulge = 0, double wing = 0)
{
    Ring r;
    r.x = x;
    zl = std::clamp(zl, zb + 0.08, std::max(zb + 0.08, zt - 0.02));
    // Card 67E: a wing rising over a wheel (fender_rise) lifts the shoulder, which may stand above the centre's top: the
    // section then dips between the wings.
    zl += wing;
    const double hb = hw - shoulder;  // the belt's half width
    const double fc = std::max(0.0, facet), sf = std::max(0.0, -facet);  // crisp, soft
    auto& h = r.half;
    h.emplace_back(0.0, zb);
    h.emplace_back((0.6 + 0.2 * fc - 0.2 * sf) * hw, zb);
    h.emplace_back((0.93 + 0.05 * fc - 0.16 * sf) * hw, zb + 0.035 - 0.02 * fc + 0.07 * sf);
    h.emplace_back(hw, zb + (0.32 - 0.08 * fc) * (zl - zb));
    h.emplace_back(hw - 0.02 * sf, zb + (0.74 + 0.1 * fc - 0.06 * sf) * (zl - zb));
    h.emplace_back(hb - 0.025 * sf, zl);  // the shoulder line: two points close together (further apart when soft)
    h.emplace_back(hb - 0.014 - 0.05 * sf, zl + 0.012 + 0.04 * sf);
    // Above: the glasshouse (g 1) or the bonnet / deck (g 0).
    const double gh = hb - 0.03 - lean;  // the glass top's half width
    const ON_2dPoint g7(hb - 0.03 - 0.45 * lean, zl + 0.45 * (zt - zl)), g8(gh, zt - 0.045), g9(0.5 * gh, zt - 0.004);
    const ON_2dPoint d7((0.8 + 0.12 * fc - 0.1 * sf) * hb, zl + (0.5 + 0.2 * fc) * (zt - zl)), d8((0.56 + 0.3 * fc - 0.12 * sf) * hb, zl + (0.82 + 0.13 * fc) * (zt - zl)),
        d9((0.28 + 0.3 * fc) * hb, zt - 0.002 + 0.6 * bulge);
    auto mix = [&](const ON_2dPoint& a, const ON_2dPoint& b) { return ON_2dPoint(a.x * g + b.x * (1 - g), a.y * g + b.y * (1 - g)); };
    h.push_back(mix(g7, d7));
    h.push_back(mix(g8, d8));
    h.push_back(mix(g9, d9));
    h.emplace_back(0.0, zt + crown * 0.15 + bulge);
    return r;
}
// The half ring's indices in carSection.
constexpr int kRocker = 3, kBelt = 6, kGlassMid = 7, kRoofEdge = 8;

// A soft box's half section (buses, trams, locomotives, a truck's cab): corners rounded with radius rc (tight), the
// glass above the belt leaning in by `lean`.
Ring boxSection(double x, double zb, double zl, double zt, double hw, double rc, double lean)
{
    Ring r;
    r.x = x;
    rc = std::min({rc, 0.45 * (zt - zb), 0.45 * hw});
    zl = std::clamp(zl, zb + rc * 1.2, zt - rc * 1.2);
    auto& h = r.half;
    h.emplace_back(0.0, zb);
    h.emplace_back(0.55 * hw, zb);
    h.emplace_back(hw - 0.45 * rc, zb + 0.02 * rc);
    h.emplace_back(hw - 0.02 * rc, zb + 0.45 * rc);
    h.emplace_back(hw, 0.5 * (zb + zl));
    h.emplace_back(hw, zl);
    h.emplace_back(hw - lean * 0.5, 0.5 * (zl + zt - rc));
    h.emplace_back(hw - lean - 0.02 * rc, zt - 0.45 * rc);
    h.emplace_back(hw - lean - 0.45 * rc, zt - 0.02 * rc);
    h.emplace_back(0.5 * (hw - lean), zt);
    h.emplace_back(0.0, zt);
    return r;
}
constexpr int kBoxBelt = 5, kBoxTopCorner = 7;

// An oval half section (fuselages, a motorcycle's tank): centre z, half width ry, half height rz, `flat` > 0 flattens
// the bottom (a floor).
Ring ovalSection(double x, double zc, double ry, double rz, int H = 8, double squareness = 0)
{
    Ring r;
    r.x = x;
    for (int j = 0; j <= H; ++j) {
        const double a = -kPi / 2 + kPi * j / H;  // -90 (bottom) .. 90 (top)
        double c = std::cos(a), s = std::sin(a);
        if (squareness > 0) {
            const double e = 2.0 / (2.0 + 4 * squareness);  // superellipse exponent
            c = std::copysign(std::pow(std::fabs(c), e), c);
            s = std::copysign(std::pow(std::fabs(s), e), s);
        }
        r.half.emplace_back(std::max(0.0, ry * c), zc + rz * s);
    }
    r.half.front().x = 0;
    r.half.back().x = 0;
    return r;
}

// Station positions from the tail to the nose: the end rows (the end itself and `endB` in), the features between,
// close ones merged, then filled so no gap is wider than `step`.
std::vector<double> stationsOf(double tail, double nose, std::vector<double> features, double step, double, double endB)
{
    std::vector<double> inner;
    std::sort(features.begin(), features.end());
    for (double f : features) {
        if (!(f > tail + endB + 0.3 * step && f < nose - endB - 0.3 * step)) continue;
        if (!inner.empty() && f - inner.back() < 0.4 * step) {
            inner.back() = (inner.back() + f) / 2;
            continue;
        }
        inner.push_back(f);
    }
    std::vector<double> m = {tail + endB};
    m.insert(m.end(), inner.begin(), inner.end());
    m.push_back(nose - endB);
    std::vector<double> out = {tail};
    for (size_t i = 0; i < m.size(); ++i) {
        if (i > 0) {
            const double gap = m[i] - m[i - 1];
            const int k = int(std::ceil(gap / step - 1e-9));
            for (int s = 1; s < k; ++s) out.push_back(m[i - 1] + gap * s / k);
        }
        out.push_back(m[i]);
    }
    out.push_back(nose);
    return out;
}

// ---------------------------------------------------------------- cars

struct CarLines {
    double tail, nose, fa, cowl, rf, rr, rgb, wb;
    bool cabin = true;
};

void addWindow(Package& p, const Skin& sk, int out, double x0, double x1, int j0, int j1, bool left, const std::string& name)
{
    if (!sk.srf || x1 <= x0) return;
    const double u0 = sk.uOfX(x0), u1 = sk.uOfX(x1);
    ON_Interval v = left ? ON_Interval(sk.vOf(j0, true), sk.vOf(j1, true)) : ON_Interval(sk.vOf(j1, false), sk.vOf(j0, false));
    addPart(p, brepOfSurface(patchOf(*sk.srf, ON_Interval(u0, u1), v, 0.004, out)), "window", name);
}

// Across the top: from index j on the left over the top centre to j on the right.
void addTopWindow(Package& p, const Skin& sk, int out, double x0, double x1, int j, const std::string& name)
{
    if (!sk.srf || x1 <= x0) return;
    const double u0 = sk.uOfX(x0), u1 = sk.uOfX(x1);
    ON_Interval v(sk.vOf(j, true), sk.vOf(j, false));
    addPart(p, brepOfSurface(patchOf(*sk.srf, ON_Interval(u0, u1), v, 0.004, out)), "window", name);
}

struct SeamLine {
    std::unique_ptr<ON_Curve> curve;
    std::string name;
};

void seamAcross(std::vector<SeamLine>& out, const Skin& sk, int o, double x, int jFrom, int jTo, bool left, const std::string& name)
{
    const double u = sk.uOfX(x);
    ON_Interval v = left ? ON_Interval(sk.vOf(jFrom, true), sk.vOf(jTo, true)) : ON_Interval(sk.vOf(jTo, false), sk.vOf(jFrom, false));
    if (auto c = isoOf(*sk.srf, 1, u, v, 0.003, o)) out.push_back({std::move(c), name});
}
void seamOverTop(std::vector<SeamLine>& out, const Skin& sk, int o, double x, int j, const std::string& name)
{
    const double u = sk.uOfX(x);
    if (auto c = isoOf(*sk.srf, 1, u, ON_Interval(sk.vOf(j, true), sk.vOf(j, false)), 0.003, o)) out.push_back({std::move(c), name});
}
void seamAlong(std::vector<SeamLine>& out, const Skin& sk, int o, double x0, double x1, int j, bool left, const std::string& name)
{
    if (x1 <= x0) return;
    const double v = sk.vOf(j, left) + (left ? 0.5 : -0.5);
    if (auto c = isoOf(*sk.srf, 0, v, ON_Interval(sk.uOfX(x0), sk.uOfX(x1)), 0.003, o)) out.push_back({std::move(c), name});
}

// The package's envelope parts the body replaces: kept (the measures and the check read them) but hidden.
void hideRoles(Package& p, const std::vector<std::string>& roles, const std::vector<std::string>& names = {})
{
    for (Part& part : p.parts) {
        if (std::find(roles.begin(), roles.end(), part.role) == roles.end()) continue;
        if (!names.empty() && std::find(names.begin(), names.end(), part.name) == names.end()) continue;
        part.hidden = true;
    }
}

// Wheel arches: per side a cylinder round each axle's wheel, from inside the tyre out past the body's side.
std::vector<std::unique_ptr<ON_Brep>> archCutters(const Package& p, double minX, double maxX)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const double d = p.n("wheel_d"), w = p.n("wheel_w"), t = p.n("track"), W = p.n("width");
    const double gap = std::max(0.035, p.n("arch_gap", 0.05));
    std::vector<double> axles;
    for (const Part& part : p.parts)
        if (part.role == "wheel" && part.geometry) {
            const double x = part.geometry->BoundingBox().Center().x;
            if (x < minX || x > maxX) continue;
            if (std::none_of(axles.begin(), axles.end(), [&](double a) { return std::fabs(a - x) < 0.05; })) axles.push_back(x);
        }
    // Card 67D: skirted rear wheels (spats=1): their arches are not cut.
    const bool spats = p.family == "car" && p.n("spats", 0) > 0.5;
    for (double x : axles)
        for (int s : {1, -1}) {
            if (spats && x < p.n("wheelbase") * 0.5) continue;
            const double yIn = t / 2 - w / 2 - 0.07, yOut = W / 2 + 0.3;
            ON_Plane pl(P(x, s * yIn, d / 2), V(0, s, 0));
            ON_Cylinder cyl(ON_Circle(pl, d / 2 + gap), yOut - yIn);
            std::unique_ptr<ON_Brep> b(ON_BrepCylinder(cyl, true, true));
            if (b) out.push_back(std::move(b));
        }
    return out;
}

// The body solid with cutters taken away (wheel arches, a pickup's bed, a convertible's cockpit); the solid unchanged
// and a note when the Boolean fails.
std::unique_ptr<ON_Brep> cutAway(Package& p, std::unique_ptr<ON_Brep> body, std::vector<std::unique_ptr<ON_Brep>> cutters, const std::string& what)
{
    if (!body || cutters.empty()) return body;
    // The result kept: one solid (or the biggest piece when a sliver came off).
    auto pick = [](BooleanResult& r) -> std::unique_ptr<ON_Brep> {
        size_t best = r.breps.size();
        double bv = -1;
        for (size_t i = 0; i < r.breps.size(); ++i) {
            if (!r.breps[i] || !r.breps[i]->IsValid() || !r.breps[i]->IsSolid()) continue;
            const double v = r.breps[i]->BoundingBox().Volume();
            if (v > bv) bv = v, best = i;
        }
        return best < r.breps.size() ? std::move(r.breps[best]) : nullptr;
    };
    std::vector<const ON_Brep*> second;
    for (auto& c : cutters)
        if (c) second.push_back(c.get());
    // Card 67D: each Boolean has a time limit (a tangent meeting can keep the intersection tracing for minutes); one that
    // gives up counts as not made (the body is left whole there and the note says so).
    auto timed = [](double seconds, const std::function<BooleanResult()>& f) {
        InterruptScope scope(InterruptScope::Clock::now() + std::chrono::milliseconds(int(seconds * 1000)), nullptr);
        BooleanResult r = f();
        if (scope.reason() != InterruptReason::None) {
            r.breps.clear();
            r.error = "gave up after " + fmtd(seconds, 0) + " s";
        }
        return r;
    };
    BooleanResult all = timed(12, [&] { return booleanSets({body.get()}, second, BooleanOp::Difference, 1e-4); });
    if (auto b = pick(all)) return b;
    // All at once failed: one cutter at a time, keeping those that work.
    int failed = 0;
    std::string error = all.error;
    for (const ON_Brep* c : second) {
        BooleanResult r = timed(8, [&] { return booleanSolids(*body, *c, BooleanOp::Difference, 1e-4); });
        std::unique_ptr<ON_Brep> b = pick(r);
        if (!b) {
            // A cutter meeting the body tangentially somewhere: tried again a little larger.
            ON_Brep bigger(*c);
            ON_Xform s = ON_Xform::ScaleTransformation(c->BoundingBox().Center(), 1.012);
            bigger.Transform(s);
            BooleanResult r2 = timed(8, [&] { return booleanSolids(*body, bigger, BooleanOp::Difference, 1e-4); });
            b = pick(r2);
        }
        if (b) body = std::move(b);
        else {
            ++failed;
            if (!r.error.empty()) error = r.error;
        }
    }
    if (failed)
        p.notes.push_back(std::to_string(failed) + " of " + std::to_string(second.size()) + " cuts for the " + what + " could not be made (" +
                          (error.empty() ? std::string("the Boolean made nothing") : error) + "): the body is left whole there");
    return body;
}

// The panel lines as parts; a line that runs over where the body was cut away (a wheel arch, a cockpit, a bed) is left
// out (it is drawn on the surface before the cuts).
void seamsInto(Package& p, std::vector<SeamLine>& seams)
{
    const ON_Brep* body = nullptr;
    for (const Part& part : p.parts)
        if (part.role == "shell") body = ON_Brep::Cast(part.geometry.get());
    int dropped = 0;
    for (auto& s : seams) {
        if (!s.curve) continue;
        if (body && body->m_F.Count() > 1) {
            bool on = true;
            for (int k = 0; k <= 8 && on; ++k) {
                ON_3dPoint near;
                const ON_3dPoint q = s.curve->PointAt(s.curve->Domain().ParameterAt(k / 8.0));
                if (dn::closestPointOn(*body, q, near) && near.DistanceTo(q) > 0.012) on = false;
            }
            if (!on) {
                ++dropped;
                continue;
            }
        }
        Part part;
        part.geometry = std::shared_ptr<const ON_Geometry>(s.curve.release());
        part.role = "seam";
        part.name = s.name;
        p.parts.push_back(std::move(part));
    }
    if (dropped) p.notes.push_back(std::to_string(dropped) + " panel lines left out: they ran over where the body was cut away");
}

// Grooves along the seams (GapCut=1): each panel line cut in, the gap's width and depth.
std::unique_ptr<ON_Brep> cutGaps(Package& p, std::unique_ptr<ON_Brep> body, const std::vector<SeamLine>& seams)
{
    if (!body || p.n("gap_cut", 0) < 0.5) return body;
    GrooveOptions o;
    o.width = std::max(0.001, p.n("gap_w", 0.004));
    o.depth = std::max(0.001, p.n("gap_d", 0.006));
    int cut = 0;
    for (const auto& s : seams) {
        if (!s.curve) continue;
        GrooveResult g = cutGroove(*body, *s.curve, o, 1e-4);
        if (g.brep) {
            body = std::move(g.brep);
            ++cut;
        }
    }
    p.notes.push_back(std::to_string(cut) + " of " + std::to_string(seams.size()) + " panel lines cut in as gaps " + fmtd(o.width * 1000, 1) + " mm wide, " +
                      fmtd(o.depth * 1000, 1) + " mm deep");
    return body;
}

std::unique_ptr<ON_Brep> liftingSurface(const P& rootLE, double rc, const P& tipLE, double tc, const V& up, double tRoot, double tTip);

// Card 67D: a line on the body surface along one side from x0 to x1 (x1 < x0 runs rearwards) whose height goes from z0
// to z1, found on each section between half-ring indices j0 and j1 (rocker to shoulder), lifted 3 mm off the surface.
std::unique_ptr<ON_Curve> sideLine(const Skin& sk, int out, double x0, double x1, double z0, double z1, bool left, int j0, int j1)
{
    if (!sk.srf) return nullptr;
    const ON_NurbsSurface& s = *sk.srf;
    const ON_Interval dv = s.Domain(1);
    auto wrapV = [&](double v) {
        while (v < dv[0]) v += dv.Length();
        while (v > dv[1]) v -= dv.Length();
        return v;
    };
    const double va = sk.vOf(j0, left), vb = sk.vOf(j1, left);
    ON_3dPointArray pts;
    const int n = 24;
    for (int k = 0; k <= n; ++k) {
        const double x = x0 + (x1 - x0) * k / n, z = z0 + (z1 - z0) * k / n;
        const double u = sk.uOfX(x);
        // z rises from va to vb on either side: bisect for the height.
        double lo = 0, hi = 1;
        for (int it = 0; it < 30; ++it) {
            const double m = (lo + hi) / 2;
            const P q = s.PointAt(u, wrapV(va + (vb - va) * m));
            (q.z < z ? lo : hi) = m;
        }
        const double v = wrapV(va + (vb - va) * (lo + hi) / 2);
        P q;
        V nn;
        if (!s.EvNormal(u, v, q, nn)) {
            q = s.PointAt(u, v);
            nn = V(0, 0, 0);
        }
        pts.Append(q + nn * (0.003 * out));
    }
    auto crv = std::make_unique<ON_NurbsCurve>();
    if (!crv->CreateClampedUniformNurbs(3, 4, pts.Count(), pts.Array())) return nullptr;
    return crv;
}

// A trim strip: the ruled surface between two lines on the body (a chrome line, a speed line, a plank's edge), so it
// shows as a band, not a hairline.
void addTrim(Package& p, std::unique_ptr<ON_Curve> a, std::unique_ptr<ON_Curve> b, const std::string& name)
{
    std::unique_ptr<ON_Brep> strip;
    if (a && b) {
        auto s = std::make_unique<ON_NurbsSurface>();
        if (s->CreateRuledSurface(*a, *b)) {
            strip = std::make_unique<ON_Brep>();
            ON_NurbsSurface* raw = s.release();
            if (!strip->Create(raw)) {
                delete raw;
                strip.reset();
            }
        }
    }
    if (!strip) {
        p.notes.push_back("the " + name + " could not be drawn");
        return;
    }
    Part part;
    part.geometry = std::shared_ptr<const ON_Geometry>(strip.release());
    part.role = "trim";
    part.name = name;
    p.parts.push_back(std::move(part));
}

// ---------------------------------------------------------------- card 67F: the greenhouse

// A v on the skin for ring index j (its Greville abscissa), unwrapped so it is above `after` when given.
double vAtIdx(const Skin& sk, int j)
{
    const ON_Interval dv = sk.srf->Domain(1);
    double v = sk.srf->GrevilleAbcissa(1, j);
    while (v < dv[0]) v += dv.Length();
    while (v > dv[1]) v -= dv.Length();
    return v;
}

// The v interval from index j0 to j1 (going up round the ring), inside the domain (false when it crosses the seam).
bool vRange(const Skin& sk, int j0, int j1, ON_Interval& out)
{
    const ON_Interval dv = sk.srf->Domain(1);
    double a = vAtIdx(sk, j0), b = vAtIdx(sk, j1);
    while (b <= a) b += dv.Length();
    if (b > dv[1] + 1e-9) {
        if (a - dv.Length() >= dv[0] - 1e-9) a -= dv.Length(), b -= dv.Length();
        else return false;
    }
    out.Set(a, b);
    return true;
}

struct HouseInputs {
    std::function<double(double)> topAt;   // the centre line's top (the silhouette) at x
    std::function<double(double)> hbAt;    // the body's half width at the belt at x
    std::function<double(double)> leanAt;  // the glass's lean in at the roof at x (tumblehome, a tapered glasshouse)
    double cowl = 0, cabinRear = 0;        // the windscreen's foot, the rear glass's foot (x)
};

// Builds the greenhouse: horizontal rings (plan outlines) from just under the belt to the roof, each the outline of
// the glasshouse at that height: the windscreen's line at the front, the rear glass's at the back (both from the
// silhouette), the sides leaning in by the tumblehome; points on the side where the pillars' edges run (the A pillar
// parallel to the windscreen, the B pillar behind the front seat, the rear pillar parallel to the rear glass) so the
// glass panes are patches between them. A point at the bottom (inside the body) and one on the roof close it.
// `atBelt`: the side's stations (the pillars' edges and middles, by tag) at the glass's foot, so the doors' cut lines
// under the belt meet them; `make` false: only those.
void buildGreenhouse(Package& p, const Anatomy& A, const HouseInputs& in, std::vector<SeamLine>& seams, std::map<std::string, double>* atBelt = nullptr,
                     bool make = true)
{
    const double cowl = in.cowl, rearX = in.cabinRear;
    // The roof's peak along the cabin.
    double xPeak = (cowl + rearX) / 2, zPeak = -1e9;
    for (double x = rearX; x <= cowl; x += 0.01)
        if (in.topAt(x) > zPeak) zPeak = in.topAt(x), xPeak = x;
    auto xFront = [&](double z) {
        if (in.topAt(cowl) >= z) return cowl;
        for (double x = cowl; x > xPeak; x -= 0.004)
            if (in.topAt(x) >= z) return x;
        return xPeak;
    };
    auto xRear = [&](double z) {
        if (in.topAt(rearX) >= z) return rearX;
        for (double x = rearX; x < xPeak; x += 0.004)
            if (in.topAt(x) >= z) return x;
        return xPeak;
    };
    const double belt0 = A.beltZ, glass0 = belt0 + 0.012;
    const double roofEdge = zPeak - 0.03;
    const double dloTop = std::min(A.dloTopZ, roofEdge - 0.035);
    if (!(dloTop > glass0 + 0.12)) {
        p.notes.push_back("the glasshouse is too low for its glass (the belt is near the roof)");
        return;
    }
    const double bowF = A.screenBow, bowR = A.rearBow;
    const double slopeA = (xFront(glass0) - xFront(dloTop)) / (dloTop - glass0);
    const double rearGlassBase = std::max(A.rearBaseZ, glass0);
    const double slopeR = rearGlassBase < dloTop - 0.05 ? (xRear(dloTop) - xRear(rearGlassBase + 0.01)) / (dloTop - rearGlassBase - 0.01) : 0.0;
    auto widthX = [](double w, double slope) { return w * std::sqrt(1 + slope * slope); };
    const char lastP = A.pillars.back();
    const double aX = 1.5 * widthX(A.pillarWidth.at('A'), slopeA), lastX = widthX(A.pillarWidth.at(lastP), std::fabs(slopeR));
    const double kB = -0.03 / std::max(0.1, dloTop - glass0);
    const size_t nOpen = A.openings.size();
    // The side's half width at (x, z): the belt's, in by a ledge, leaning in up to the roof, rounded over the rail.
    const double ledge = 0.03;
    auto sideY = [&](double x, double z) {
        const double t = std::clamp((z - glass0) / std::max(0.1, roofEdge - glass0), 0.0, 1.0);
        double y = in.hbAt(x) - ledge - in.leanAt(x) * (0.75 * t + 0.25 * t * t);
        const double r = 0.04;
        if (z > roofEdge - r) {
            const double s = std::clamp((z - (roofEdge - r)) / r, 0.0, 1.0);
            y -= r * (1 - std::sqrt(std::max(0.0, 1 - s * s)));
        }
        return std::max(0.1, y);
    };
    // One ring: the left half from the rear centre to the front centre (tagged), then the right half mirrored.
    struct Pt {
        double x, y;
        std::string tag;
    };
    auto halfRing = [&](double z) {
        const double zc = std::clamp(z, glass0, dloTop);
        const double zo = std::clamp(z, belt0 - 0.2, roofEdge - 0.002);
        const double xF = xFront(zo), xR = xRear(zo);
        const double xA = xF - bowF, xRC = xR + bowR;
        // The side's stations, front to rear.
        std::vector<Pt> s;
        auto st = [&](double x, const std::string& tag) { s.push_back({x, 0, tag}); };
        st(xA - 0.012, "acorner");
        st(xA - 0.35 * aX, "aframe");
        const double e1 = xA - aX;  // the A pillar's rear edge runs parallel to the windscreen's line
        st(e1, "o0f");
        // Each opening's rear edge and the next one's front edge round a pillar's middle.
        double front = e1;
        for (size_t k = 0; k < nOpen; ++k) {
            const bool lastOpening = k + 1 == nOpen;
            double rear;
            if (lastOpening) rear = xRC + lastX;  // parallel to the rear glass
            else {
                const double mid = (k == 0 ? A.bX : A.cX) + kB * (zc - glass0);
                rear = mid + A.pillarWidth.at(char('B' + k)) / 2;
            }
            const int fills = k == 0 ? 2 : (nOpen == 3 && k == 2 ? 1 : 2);
            for (int i = 1; i <= fills; ++i) st(front + (rear - front) * i / (fills + 1), "o" + std::to_string(k) + "fill" + std::to_string(i));
            st(rear, "o" + std::to_string(k) + "r");
            if (!lastOpening) {
                const double mid = (k == 0 ? A.bX : A.cX) + kB * (zc - glass0);
                st(mid, std::string("p") + char('B' + k) + "mid");
                front = mid - A.pillarWidth.at(char('B' + k)) / 2;
                st(front, "o" + std::to_string(k + 1) + "f");
            }
        }
        st(s.back().x - 0.025, "lastframe");
        st(0, "lastfill");  // set below, between the frame and the corner
        st(xRC + 0.012, "rcorner");
        // In order, at least 1 cm apart; squeezed between the corners when they run past the rear corner.
        for (size_t i = 1; i + 2 < s.size(); ++i) s[i].x = std::min(s[i].x, s[i - 1].x - 0.01);
        s[s.size() - 2].x = 0.5 * (s[s.size() - 3].x + s.back().x);
        if (s[s.size() - 3].x < s.back().x + 0.03) {
            const double a0 = s[0].x, a1 = s[s.size() - 3].x, b1 = s.back().x + 0.03 + 0.01 * double(s.size());
            for (size_t i = 1; i + 2 < s.size(); ++i) s[i].x = a0 + (s[i].x - a0) * (a0 - b1) / std::max(1e-6, a0 - a1);
            s[s.size() - 2].x = 0.5 * (s[s.size() - 3].x + s.back().x);
        }
        for (Pt& q : s) q.y = sideY(q.x, z);
        // The faces: the windscreen bowed forward, the rear glass bowed back.
        const double yS = sideY(xA, z), yR = sideY(xRC, z);
        const double sEdge = 1 - std::min(0.3, 0.055 / yS), sEdgeR = 1 - std::min(0.3, 0.05 / yR);
        std::vector<Pt> half;
        half.push_back({xR, 0, "R0"});
        for (double sv : {0.33, 0.66}) half.push_back({xR + bowR * sv * sv, sv * yR, "r" + std::to_string(int(sv * 100))});
        half.push_back({xR + bowR * sEdgeR * sEdgeR, sEdgeR * yR, "redge"});
        half.push_back({xR + bowR * 0.97 * 0.97, 0.97 * yR, "r97"});
        for (auto it = s.rbegin(); it != s.rend(); ++it) half.push_back(*it);
        half.push_back({xF - bowF * 0.97 * 0.97, 0.97 * yS, "f97"});
        half.push_back({xF - bowF * sEdge * sEdge, sEdge * yS, "fedge"});
        for (double sv : {0.66, 0.33}) half.push_back({xF - bowF * sv * sv, sv * yS, "f" + std::to_string(int(sv * 100))});
        half.push_back({xF, 0, "F0"});
        return half;
    };
    if (atBelt)
        for (const Pt& q : halfRing(glass0)) (*atBelt)[q.tag] = q.x;
    if (!make) return;
    // Heights: two under the glass (inside the body), the glass's foot, two between, the DLO's top, the rail, the roof's edge.
    const std::vector<double> zs = {belt0 - 0.085, belt0 - 0.035, glass0, glass0 + (dloTop - glass0) / 3, glass0 + 2 * (dloTop - glass0) / 3, dloTop,
                                    dloTop + 0.5 * (roofEdge - dloTop), roofEdge - 0.004};
    std::vector<std::vector<P>> rows;
    std::vector<double> along;
    std::vector<std::string> tags;  // "L:o0f" ...
    int start = -1;
    for (double z : zs) {
        const auto half = halfRing(z);
        std::vector<P> ring;
        std::vector<std::string> tg;
        for (const Pt& q : half) {
            ring.emplace_back(q.x, q.y, z);
            tg.push_back((q.tag == "R0" || q.tag == "F0" ? "C:" : "L:") + q.tag);
        }
        for (size_t i = half.size() - 2; i >= 1; --i) {
            ring.emplace_back(half[i].x, -half[i].y, z);
            tg.push_back("R:" + half[i].tag);
        }
        // Start the ring on the right A pillar (no pane crosses the surface's seam there).
        if (start < 0) start = int(std::find(tg.begin(), tg.end(), std::string("R:aframe")) - tg.begin());
        std::rotate(ring.begin(), ring.begin() + start, ring.end());
        std::rotate(tg.begin(), tg.begin() + start, tg.end());
        if (tags.empty()) tags = tg;
        rows.push_back(ring);
        along.push_back(z);
    }
    const auto first = halfRing(zs.front()), last = halfRing(zs.back());
    std::vector<std::vector<P>> all;
    std::vector<double> allAlong;
    all.push_back({P(0.5 * (first.front().x + first.back().x), 0, belt0 - 0.13)});
    allAlong.push_back(belt0 - 0.13);
    for (size_t i = 0; i < rows.size(); ++i) all.push_back(rows[i]), allAlong.push_back(along[i]);
    all.push_back({P(0.5 * (last.front().x + last.back().x), 0, zPeak + 0.004)});
    allAlong.push_back(zPeak + 0.004);
    // More fitting passes than the body's: the pillars' edges are close together round the corners.
    Skin sk = skinOfRows(all, 6, allAlong);
    if (!sk.srf) {
        p.notes.push_back("the greenhouse could not be made");
        return;
    }
    const int out = outwardOf(*sk.srf, P(xPeak, 0, (belt0 + zPeak) / 2));
    std::unique_ptr<ON_Brep> solid = solidOf(*sk.srf);
    if (!solid) {
        p.notes.push_back("the greenhouse did not close");
        return;
    }
    addPart(p, std::move(solid), "shell", "greenhouse");
    const size_t ghIndex = p.parts.size() - 1;
    auto idx = [&](const std::string& t) {
        auto it = std::find(tags.begin(), tags.end(), t);
        return it == tags.end() ? -1 : int(it - tags.begin());
    };
    const double uG0 = sk.uOfX(glass0), uTop = sk.uOfX(dloTop);
    auto pane = [&](int j0, int j1, double u0, double u1, double lift, const std::string& role, const std::string& name) {
        ON_Interval v;
        if (j0 < 0 || j1 < 0 || !vRange(sk, j0, j1, v)) return;
        addPart(p, brepOfSurface(patchOf(*sk.srf, ON_Interval(u0, u1), v, lift, out)), role, name);
    };
    // The glass: the windscreen between the A pillars, each opening's pane between its pillars, the rear glass.
    // A one-bow roof (arc_roof, a language's): the windscreen runs on up into the roof (a glass roof over the front seats).
    const double uScreenTop = p.n("arc_roof", 0) > 0.3 ? sk.uOfX(roofEdge - 0.004) : uTop;
    pane(idx("L:fedge"), idx("R:fedge"), uG0, uScreenTop, 0.004, "window", "windscreen");
    pane(idx("R:redge"), idx("L:redge"), sk.uOfX(std::max(glass0, A.rearBaseZ + 0.015)), uTop, 0.004, "window", "rear glass");
    for (size_t k = 0; k < nOpen; ++k) {
        const std::string o = "o" + std::to_string(k);
        pane(idx("L:" + o + "r"), idx("L:" + o + "f"), uG0, uTop, 0.004, "window", A.openings[k].name + " left");
        pane(idx("R:" + o + "f"), idx("R:" + o + "r"), uG0, uTop, 0.004, "window", A.openings[k].name + " right");
    }
    // A floating roof: the B and rear pillars blacked out.
    if (A.pillarsBlack) {
        for (size_t k = 0; k + 1 < nOpen; ++k) {
            const std::string a = "o" + std::to_string(k) + "r", b = "o" + std::to_string(k + 1) + "f";
            const std::string nm = std::string(1, char('B' + k)) + "-pillar black";
            pane(idx("L:" + b), idx("L:" + a), uG0, uTop, 0.003, "trim", nm + " left");
            pane(idx("R:" + a), idx("R:" + b), uG0, uTop, 0.003, "trim", nm + " right");
        }
        const std::string lr = "o" + std::to_string(nOpen - 1) + "r";
        const std::string nm = std::string(1, lastP) + "-pillar black";
        // Round the corner onto the rear face (under the rear glass's edge): the side glass reads as running on to it.
        pane(idx("L:r33"), idx("L:" + lr), uG0, uTop, 0.003, "trim", nm + " left");
        pane(idx("R:" + lr), idx("R:r33"), uG0, uTop, 0.003, "trim", nm + " right");
    }
    // The doors' frames: round the door glass on the pillars and under the rail.
    const double frameZ = dloTop + 0.35 * (roofEdge - dloTop), uFrame = sk.uOfX(frameZ);
    auto isoV = [&](const std::string& t, double u0, double u1, const std::string& name) {
        const int j = idx(t);
        if (j < 0) return;
        if (auto c = isoOf(*sk.srf, 0, vAtIdx(sk, j), ON_Interval(u0, u1), 0.003, out)) seams.push_back({std::move(c), name});
    };
    for (const char* sd : {"L", "R"}) {
        const std::string side = std::string(sd) == "L" ? " left" : " right";
        const std::string S = std::string(sd) + ":";
        isoV(S + "aframe", sk.uOfX(belt0 - 0.03), uFrame, "front door frame front" + side);
        // The rear end of the last door: the pillar's middle behind it, or its glass's frame.
        int lastDoor = -1;
        for (size_t k = 0; k < nOpen; ++k)
            if (A.openings[k].door) lastDoor = int(k);
        std::string rearTag;
        if (lastDoor >= 0) rearTag = size_t(lastDoor) + 1 == nOpen ? "lastframe" : std::string("p") + char('B' + lastDoor) + "mid";
        for (size_t k = 0; k + 1 < nOpen && int(k) < lastDoor + 1; ++k) isoV(S + "p" + char('B' + k) + "mid", sk.uOfX(belt0 - 0.03), uFrame, std::string("door frame ") + char('B' + k) + side);
        if (!rearTag.empty()) {
            if (rearTag == "lastframe") isoV(S + rearTag, sk.uOfX(belt0 - 0.03), uFrame, "rear door frame rear" + side);
            // Under the rail from the rear frame to the A pillar: walked ring point by ring point along that side (so it
            // never runs the long way round the ring), four samples a span, on the surface and lifted.
            const int a = idx(S + "aframe"), b = idx(S + rearTag);
            if (a >= 0 && b >= 0) {
                const int j0 = std::min(a, b), j1 = std::max(a, b);
                ON_3dPointArray pts;
                const ON_Interval dv = sk.srf->Domain(1);
                for (int j = j0; j < j1; ++j) {
                    double va = vAtIdx(sk, j), vb = vAtIdx(sk, j + 1);
                    if (vb < va) vb += dv.Length();
                    for (int k = 0; k < 4; ++k) {
                        double vv = va + (vb - va) * k / 4.0;
                        if (vv > dv[1]) vv -= dv.Length();
                        P q;
                        V nn;
                        if (sk.srf->EvNormal(uFrame, vv, q, nn)) pts.Append(q + nn * (0.003 * out));
                    }
                }
                P q;
                V nn;
                if (sk.srf->EvNormal(uFrame, vAtIdx(sk, j1), q, nn)) pts.Append(q + nn * (0.003 * out));
                if (pts.Count() >= 2) seams.push_back({std::make_unique<ON_PolylineCurve>(pts), "door frame top" + side});
            }
            (void)ghIndex;
        }
    }
}

// The doors' cut lines on the body under the belt: a line on the side through (x, z) points (rocker to shoulder).
std::unique_ptr<ON_Curve> sidePath(const Skin& sk, int out, const std::vector<ON_2dPoint>& xz, bool left, int j0, int j1)
{
    if (!sk.srf || xz.size() < 2) return nullptr;
    const ON_NurbsSurface& s = *sk.srf;
    const ON_Interval dv = s.Domain(1);
    auto wrapV = [&](double v) {
        while (v < dv[0]) v += dv.Length();
        while (v > dv[1]) v -= dv.Length();
        return v;
    };
    const double va = sk.vOf(j0, left), vb = sk.vOf(j1, left);
    // Resampled along the path.
    std::vector<double> cum = {0};
    for (size_t i = 1; i < xz.size(); ++i) cum.push_back(cum.back() + std::hypot(xz[i].x - xz[i - 1].x, xz[i].y - xz[i - 1].y));
    ON_3dPointArray pts;
    const int n = 28;
    for (int k = 0; k <= n; ++k) {
        const double d = cum.back() * k / n;
        size_t i = 1;
        while (i + 1 < xz.size() && cum[i] < d) ++i;
        const double t = cum[i] > cum[i - 1] ? (d - cum[i - 1]) / (cum[i] - cum[i - 1]) : 0;
        const double x = xz[i - 1].x + (xz[i].x - xz[i - 1].x) * t, z = xz[i - 1].y + (xz[i].y - xz[i - 1].y) * t;
        const double u = sk.uOfX(x);
        double lo = 0, hi = 1;
        for (int it = 0; it < 30; ++it) {
            const double m = (lo + hi) / 2;
            const P q = s.PointAt(u, wrapV(va + (vb - va) * m));
            (q.z < z ? lo : hi) = m;
        }
        const double v = wrapV(va + (vb - va) * (lo + hi) / 2);
        P q;
        V nn;
        if (!s.EvNormal(u, v, q, nn)) {
            q = s.PointAt(u, v);
            nn = V(0, 0, 0);
        }
        pts.Append(q + nn * (0.003 * out));
    }
    auto crv = std::make_unique<ON_NurbsCurve>();
    if (!crv->CreateClampedUniformNurbs(3, 4, pts.Count(), pts.Array())) return nullptr;
    return crv;
}

// The door cuts by the anatomy's hard points: the front door's front edge from behind the front arch up to the A
// pillar's foot, its rear edge at the B pillar, the rear door's rear edge round the rear arch up to the rear pillar's
// foot, the doors' bottom along the sill.
// An open car's windscreen: curved glass from the cowl up to its header (a little bowed forward in plan), framed by its
// A pillars and a header rail.
void openScreen(Package& p, const Anatomy& A, double halfAtCowl)
{
    const double foot = A.beltZ + 0.005, top = A.beltZ + 0.38;
    const double yF = halfAtCowl - 0.08, yT = yF - 0.07;
    const double xF = A.cowlX, xT = A.headerX;
    auto at = [&](double s, double t) {
        const double y = s * (yF + (yT - yF) * t), x = (xF + (xT - xF) * t) - A.screenBow * s * s;
        return P(x, y, foot + (top - foot) * t);
    };
    auto normal = [&](double s, double t) {
        const V up = at(s, std::min(1.0, t + 0.05)) - at(s, std::max(0.0, t - 0.05)), across = at(std::min(1.0, s + 0.05), t) - at(std::max(-1.0, s - 0.05), t);
        V n = ON_CrossProduct(across, up);
        n.Unitize();
        if (n.x < 0) n = -n;
        return n;
    };
    auto grid = [&](double s0, double s1, double t0, double t1, int nu, int nv, bool alongS, std::vector<std::vector<P>>& g, std::vector<std::vector<V>>& n) {
        g.clear(), n.clear();
        for (int i = 0; i < nu; ++i) {
            std::vector<P> row;
            std::vector<V> nr;
            for (int j = 0; j < nv; ++j) {
                const double a = double(i) / (nu - 1), b = double(j) / (nv - 1);
                const double s = alongS ? s0 + (s1 - s0) * a : s0 + (s1 - s0) * b, t = alongS ? t0 + (t1 - t0) * b : t0 + (t1 - t0) * a;
                row.push_back(at(s, t));
                nr.push_back(normal(std::clamp(s, -1.0, 1.0), std::clamp(t, 0.0, 1.0)));
            }
            g.push_back(row);
            n.push_back(nr);
        }
    };
    std::vector<std::vector<P>> g;
    std::vector<std::vector<V>> n;
    grid(-0.97, 0.97, 0.0, 0.95, 11, 4, true, g, n);
    addPart(p, conformalSlab(g, n, 0.003, 0.003), "window", "windscreen");
    for (int s : {1, -1}) {
        grid(s * 0.955, s * 1.03, 0.0, 1.0, 5, 2, false, g, n);
        if (s < 0) {
            for (auto& r : g) std::reverse(r.begin(), r.end());
            for (auto& r : n) std::reverse(r.begin(), r.end());
        }
        addPart(p, conformalSlab(g, n, 0.006, 0.012), "trim", s > 0 ? "A-pillar left" : "A-pillar right");
    }
    grid(-1.03, 1.03, 0.94, 1.04, 11, 2, true, g, n);
    addPart(p, conformalSlab(g, n, 0.006, 0.012), "trim", "windscreen header pillar");
}

void doorCuts(std::vector<SeamLine>& seams, const Skin& sk, int out, Anatomy A, double archGap, int jLo, int jHi, const std::map<std::string, double>& st)
{
    const double archR = A.wheelR + archGap;
    const double frontArchRear = A.frontAxle - archR;
    // Where the greenhouse's pillars stand at the belt (the frames' lines above meet the cuts below).
    auto at = [&](const char* tag, double fallback) {
        auto it = st.find(tag);
        return it == st.end() ? fallback : it->second;
    };
    A.frontDoorFrontX = std::min(at("aframe", A.frontDoorFrontX), frontArchRear - 0.06);
    A.bX = at("pBmid", A.bX);
    if (A.openings.size() >= 3) A.rearDoorRearX = at("pCmid", A.rearDoorRearX);
    else if (A.doors >= 2) A.rearDoorRearX = at("lastframe", A.rearDoorRearX);
    const double ffBottom = std::min(frontArchRear - 0.06, A.frontDoorFrontX), ffTop = A.frontDoorFrontX;
    const double sill = A.sillZ, beltF = A.beltAt(ffTop) - 0.004;
    for (bool left : {true, false}) {
        const std::string side = left ? " left" : " right";
        auto add = [&](const std::vector<ON_2dPoint>& xz, const std::string& name) {
            if (auto c = sidePath(sk, out, xz, left, jLo, jHi)) seams.push_back({std::move(c), name + side});
        };
        add({ON_2dPoint(ffBottom, sill), ON_2dPoint(ffTop, beltF)}, "front door front edge");
        const bool two = A.doors >= 2;
        add({ON_2dPoint(A.bX, sill), ON_2dPoint(A.bX, A.beltAt(A.bX) - 0.004)}, two ? "front door rear edge" : "door rear edge");
        double rearBottom = A.bX;
        if (two) {
            // Round the rear arch (a dogleg) when the door reaches over it.
            const double r2 = archR + 0.07, xr = A.rearDoorRearX, zTop = A.beltAt(xr) - 0.004;
            std::vector<ON_2dPoint> path;
            if (xr > r2 + 0.04) {
                path = {ON_2dPoint(xr, sill), ON_2dPoint(xr, zTop)};
                rearBottom = xr;
            } else {
                const double c = A.wheelR;
                const double phi0 = std::asin(std::clamp((sill - c) / r2, -1.0, 1.0));
                const double phi1 = std::acos(std::clamp((xr + 0.03) / r2, -1.0, 1.0));
                for (int k = 0; k <= 8; ++k) {
                    const double phi = phi0 + (std::max(phi1, phi0 + 0.1) - phi0) * k / 8.0;
                    path.emplace_back(r2 * std::cos(phi), c + r2 * std::sin(phi));
                }
                path.emplace_back(xr, zTop);
                rearBottom = r2 * std::cos(phi0);
            }
            add(path, "rear door rear edge");
        }
        add({ON_2dPoint(ffBottom, sill), ON_2dPoint(rearBottom, sill)}, "sill line");
    }
}

void buildCar(Package& p)
{
    const double wb = p.n("wheelbase"), fo = p.n("front_overhang"), ro = p.n("rear_overhang");
    const double fa = wb, tail = -ro, nose = wb + fo, W = p.n("width"), gc = p.n("ground_clearance"), d = p.n("wheel_d");
    const double belt = p.n("belt"), roof = p.n("roof"), noseZ = p.n("nose"), deck = p.n("deck");
    const double fl = p.n("front_lip"), rl = p.n("rear_lip");
    auto ax = [&](double aft) { return fa - aft; };
    const double cowl = ax(p.n("cowl")), rf = ax(p.n("roof_front")), rr = ax(p.n("roof_rear"));
    const double rgb = std::max(ax(p.n("rear_glass_base")), tail + 0.06);
    const std::string& f = p.form;
    const double lean = p.n("tumblehome");
    const double shoulder = p.n("shoulder", 0.035), crown = p.n("crown", 0.03);
    const double prN = p.n("plan_round", f == "van" ? 0.35 : 0.45), prT = p.n("plan_round_rear", 0.35);
    const bool open = roof <= belt + 0.05;  // a convertible: roof down
    const bool pickup = f == "pickup";
    const double cabBack = rr - 0.05;
    const double zr = std::max(deck, belt);
    const double beltRise = p.n("belt_rise", f == "sports" || f == "fastback" ? 0.04 : 0.02);

    // Profiles along x.
    const double runF = std::max({0.05, (fl - gc) * 2.5, 0.3 * fo}), runR = std::max({0.05, (rl - gc) * 2.5, 0.3 * ro});
    Table bottom{{tail, rl - 0.02}, {tail + runR, gc}, {nose - runF, gc}, {nose, fl - 0.02}};
    Table top;
    if (open) {
        top = Table{{tail, deck - 0.04}, {tail + 0.15, deck}, {cowl, belt + 0.01}, {nose - 0.25, noseZ + 0.01}, {nose, noseZ - 0.05}};
    } else if (pickup) {
        top = Table{{tail, deck - 0.02}, {cabBack - 0.03, deck}, {cabBack + 0.03, roof - 0.08}, {rr, roof}, {rf, roof}, {cowl, belt}, {nose - 0.25, noseZ + 0.01}, {nose, noseZ - 0.05}};
    } else if (rr - tail < 0.3) {
        // Card 67D (a 67B fault): a roof running to the tail (a van, a one-box): the roof comes down only at the very
        // end; the deck's point behind it would have pulled the roof line down to the deck over the cabin.
        top = Table{{tail, roof - 0.1}, {tail + 0.1, roof - 0.015}, {std::max(rr, tail + 0.2), roof}, {rf, roof}, {cowl, belt}, {nose - 0.25, noseZ + 0.01}, {nose, noseZ - 0.05}};
    } else {
        top = Table{{tail, deck - 0.05}, {tail + 0.12, deck}, {rgb, zr}, {rr, roof}, {rf, roof}, {cowl, belt}, {nose - 0.25, noseZ + 0.01}, {nose, noseZ - 0.05}};
    }
    // The belt: the shoulder line, rising a little to the rear (a wedge), never above the top.
    Table beltLine{{nose, noseZ - 0.06}, {cowl, belt - 0.02}, {rgb, belt + beltRise - 0.02}, {tail, std::min(deck, belt + beltRise) - 0.06}};
    // Card 67E: the languages' side profiles, each 0 leaving the body as it was.
    //  - wedge_line (0..1): the bonnet, the shoulder and the deck pulled onto one straight line rising from the nose to the
    //    tail (the glasshouse sits on it);
    //  - arc_roof (0..1): the top one arc from the nose over the cabin down to the tail (a one-bow silhouette);
    //  - fender_rise_f / fender_rise_r (metres): the shoulder rising over the front / rear wheels (wings standing above
    //    the bonnet and the deck: the coachbuilt wing line, a muscle car's hips).
    const double wedgeLine = std::clamp(p.n("wedge_line", 0), 0.0, 1.0), arcRoof = std::clamp(p.n("arc_roof", 0), 0.0, 1.0);
    const double riseF = std::max(0.0, p.n("fender_rise_f", 0)), riseR = std::max(0.0, p.n("fender_rise_r", 0));
    if (wedgeLine > 0 && !open && !pickup) {
        const double zTail = std::max(deck, belt + beltRise);
        // The line clears the front wheel's arch (its cut must not go through the bonnet): the nose raised as needed.
        const double k = (nose - fa) / std::max(0.5, nose - tail), clear = d + std::max(0.035, p.n("arch_gap", 0.05)) + 0.08;
        const double z0 = std::max(noseZ, k < 0.95 ? (clear - zTail * k) / (1 - k) : noseZ);
        auto line = [&](double x) { return z0 + (zTail - z0) * (nose - x) / std::max(0.5, nose - tail); };
        auto pull = [&](Table& t, double off, double x0, double x1) {
            for (auto& [x, z] : t.pts)
                if (x <= x0 || x >= x1) z = z + wedgeLine * (line(x) + off - z);
        };
        pull(top, 0.0, rgb + 0.01, cowl - 0.01);
        pull(beltLine, -0.05, -1e9, 1e9);
        top.pts.push_back({cowl + 0.5 * (nose - cowl), line(cowl + 0.5 * (nose - cowl))});
        top.sortIt();
    }
    if (arcRoof > 0 && !open && !pickup) {
        const double xp = 0.5 * (rf + rr), zEnd = std::max(deck, belt + 0.06);
        auto arc = [&](double x) {
            if (x >= xp) return noseZ + (roof - noseZ) * std::sin(0.5 * kPi * std::clamp((nose - x) / std::max(0.3, nose - xp), 0.0, 1.0));
            const double t = std::clamp((xp - x) / std::max(0.3, xp - tail), 0.0, 1.0);
            return zEnd + (roof - zEnd) * std::pow(std::cos(0.5 * kPi * t), 0.8);
        };
        Table t2;
        for (int k = 0; k <= 24; ++k) {
            const double x = tail + (nose - tail) * k / 24.0;
            t2.pts.push_back({x, top.at(x) + arcRoof * (arc(x) - top.at(x))});
        }
        t2.pts.front().second = top.at(tail);
        t2.pts.back().second = top.at(nose);
        t2.sortIt();
        top = t2;
    }
    // The profiles eased over about 0.3 m (their corners would make the highlight lines snake where the sections pass them).
    auto eased = [](const Table& t, double x) { return (t.at(x - 0.15) + 2 * t.at(x - 0.075) + 2 * t.at(x) + 2 * t.at(x + 0.075) + t.at(x + 0.15)) / 8; };
    // Card 67E (a 67B-67D fault: a dark hole at the wedge's front arch): over a wheel the body stays above its arch, so
    // the arch's cut never goes through the top (a low nose or a wedge line used to dip under the front arch's top).
    const double archRad = d / 2 + std::max(0.035, p.n("arch_gap", 0.05));
    auto archFloor = [&](double x) {
        double z = -1e9;
        for (double ax : {0.0, fa}) {
            const double dx = std::fabs(x - ax);
            if (dx < archRad + 0.08) z = std::max(z, d / 2 + std::sqrt(std::max(0.0, archRad * archRad - std::min(dx, archRad) * std::min(dx, archRad))) + 0.04);
        }
        return z;
    };
    auto topAt = [&](double x) { return std::max(eased(top, x), archFloor(x) + 0.03); };
    auto riseAt = [&](double x) {
        auto bumpOf = [&](double t) { return t >= 1 ? 0.0 : 0.5 + 0.5 * std::cos(t * kPi); };
        return riseF * bumpOf(std::fabs(x - fa) / (0.95 * d)) + riseR * bumpOf(std::fabs(x) / (0.95 * d));
    };
    auto beltAt = [&](double x) { return std::max(std::min(eased(beltLine, x), topAt(x) - 0.03), std::min(archFloor(x), topAt(x) - 0.03)); };
    auto glassAt = [&](double x) { return smooth01((topAt(x) - beltAt(x) - 0.06) / 0.22); };
    // Card 67F: the greenhouse is its own surface standing on the belt (VehicleAnatomy.h): over the cabin the body under
    // it stops at the belt (a deck the glasshouse stands on); behind the cabin it is the deck's height at most.
    const Anatomy A = anatomyBuilt() ? anatomyOf(p) : Anatomy();
    const bool house = !open && A.car;
    const double cabinRear = pickup ? cabBack : rgb;
    auto rawLow = [&](double x) {
        const double t = topAt(x);
        if (x >= cowl) return t;
        if (x <= cabinRear) return std::min(t, pickup ? deck : zr);
        // A bonnet standing above the belt at the cowl (a wedge line) comes down to the deck over half a metre, not in a
        // step under the windscreen's foot.
        const double over = std::max(0.0, topAt(cowl) - (beltAt(cowl) + 0.025));
        return std::min(t, beltAt(x) + 0.025 + over * smooth01(1 - (cowl - x) / 0.5));
    };
    auto lowTopAt = [&](double x) {
        if (!house) return topAt(x);
        const double z = (rawLow(x - 0.12) + 2 * rawLow(x - 0.06) + 2 * rawLow(x) + 2 * rawLow(x + 0.06) + rawLow(x + 0.12)) / 8;
        return std::max(z, archFloor(x) + 0.03);
    };

    std::vector<double> features = {0.0, fa, cowl, rf, rr, rgb, (rf + rr) / 2, (cowl + rf) / 2, (rr + rgb) / 2, tail + runR, nose - runF, nose - 0.25};
    if (pickup) features.insert(features.end(), {cabBack - 0.03, cabBack + 0.03});
    // Card 67D: the form languages' section and plan controls (each 0 leaves the 67B body as it was).
    const double waist = p.n("waist", 0), flareF = p.n("flare_front", 0), flareR = p.n("flare_rear", 0), tailCut = std::clamp(p.n("tail_cut", 0), 0.0, 1.0);
    const double taper = std::clamp(p.n("tail_taper", 0), 0.0, 1.0), facet = std::clamp(p.n("facet", 0), -1.0, 1.0), bulge = p.n("hood_bulge", 0);
    const double glassTaper = p.n("glass_taper", 0);
    if (waist > 0 || flareF > 0 || flareR > 0) features.insert(features.end(), {fa / 2, fa * 0.25, fa * 0.75});
    const double sideReach = 0.75 * d;  // a flare's half run along the body
    auto bump = [](double t) { return t >= 1 ? 0.0 : std::cos(t * kPi / 2) * std::cos(t * kPi / 2); };
    // The half width the plan adds (flares) or takes away (a waist, a teardrop's tail) at x, and how much of it the
    // shoulder takes (the glasshouse stays where it was over flares and a waist).
    auto widthAt = [&](double x) {
        double dw = 0;
        if (waist > 0) dw -= waist * bump(std::fabs(x - fa / 2) / (fa * 0.42));
        if (flareF > 0) dw += flareF * bump(std::fabs(x - fa) / sideReach);
        if (flareR > 0) dw += flareR * bump(std::fabs(x) / sideReach);
        return dw;
    };
    auto hwAt = [&](double x) {
        double hw = planHalf(x, tail, nose, W / 2, prN, prT);
        if (const double x0 = -0.5 * d; taper > 0 && x < x0) hw *= 1 - 0.75 * taper * std::pow(std::clamp((x0 - x) / std::max(0.2, x0 - tail), 0.0, 1.0), 1.1);
        return hw + widthAt(x);
    };
    auto shAt = [&](double x) {
        const double dw = widthAt(x);
        return dw >= 0 ? shoulder + dw : std::max(0.005, shoulder + 0.5 * dw);
    };
    const auto xs = stationsOf(tail, nose, features, 0.36, 0.0, 0.12);
    std::vector<Ring> rings;
    for (size_t i = 0; i < xs.size(); ++i) {
        const double x = xs[i];
        double hw = planHalf(x, tail, nose, W / 2, prN, prT);
        // A teardrop's tail narrows behind the rear wheels (so a skirt still covers them).
        if (const double x0 = -0.5 * d; taper > 0 && x < x0) hw *= 1 - 0.75 * taper * std::pow(std::clamp((x0 - x) / std::max(0.2, x0 - tail), 0.0, 1.0), 1.1);
        const double dw = widthAt(x);
        // The bonnet's bulge: between the windscreen's foot and the nose's rounding, over the bonnet only.
        double bl = 0;
        if (bulge > 0 && x > cowl && x < nose - 0.2) bl = bulge * smooth01((x - cowl) / 0.25) * smooth01((nose - 0.2 - x) / 0.35) * (1 - glassAt(x));
        // The glasshouse narrowing to the rear (in plan): more lean towards the rear of the cabin.
        const double leanX = lean + glassTaper * smooth01((rf - x) / std::max(0.3, rf - rgb));
        // A flare widens the side under the shoulder (the belt stays); a waist takes half from the shoulder, half from the
        // belt.
        const double sh = dw >= 0 ? shoulder + dw : std::max(0.005, shoulder + 0.5 * dw);
        Ring r = house ? carSection(x, eased(bottom, x), beltAt(x), lowTopAt(x), hw + dw, sh, 0, 0, x > cabinRear && x < cowl ? crown * 0.2 : crown, facet, bl, riseAt(x))
                       : carSection(x, eased(bottom, x), beltAt(x), topAt(x), hw + dw, sh, leanX * glassAt(x), glassAt(x), crown, facet, bl, riseAt(x));
        // The flat ends round into the sides; a cut-off tail stays almost full at its end (a flat face).
        if (i == 0) r = scaled(r, 0.72 + 0.26 * tailCut, 0.8 + 0.18 * tailCut, x);
        else if (i + 1 == xs.size()) r = scaled(r, 0.72, 0.8, x);
        else if (i == 1 || i + 2 == xs.size()) r = scaled(r, 0.96, 0.97, x);
        rings.push_back(std::move(r));
    }
    auto mid = [](const Ring& r) { return P(r.x, 0, (r.half.front().y + r.half.back().y) / 2); };
    Skin sk = skinAlongX(rings, mid(rings.front()), mid(rings.back()));
    if (!sk.srf) {
        p.notes.push_back("the body surface could not be made");
        return;
    }
    const int out = outwardOf(*sk.srf, P((tail + nose) / 2, 0, (gc + belt) / 2));
    std::unique_ptr<ON_Brep> body = solidOf(*sk.srf);
    if (!body) {
        p.notes.push_back("the body surface did not close");
        return;
    }
    // Cut: the wheel arches; a pickup's bed; a convertible's cockpit.
    std::vector<std::unique_ptr<ON_Brep>> cutters = archCutters(p, tail, nose);
    if (pickup) {
        const double bedFloor = deck - (p.luggage.size() >= 3 ? p.luggage[2] : 0.5);
        const double hw = W / 2 - shoulder - 0.06;
        // Card 67F: with the greenhouse the bed's front wall stands a little further back (clear of the cab's deck).
        const double bf = cabBack - (house ? 0.17 : 0.07);
        const P c[8] = {P(tail + 0.07, -hw, bedFloor), P(bf, -hw, bedFloor), P(bf, hw, bedFloor), P(tail + 0.07, hw, bedFloor),
                        P(tail + 0.07, -hw, deck + 1), P(bf, -hw, deck + 1), P(bf, hw, deck + 1), P(tail + 0.07, hw, deck + 1)};
        cutters.emplace_back(ON_BrepBox(c));
    }
    if (open) {
        const double x0 = ax(p.n("first_row") + std::max(0.0, p.n("rows") - 1) * p.n("row_pitch")) - 0.45, x1 = cowl - 0.12;
        const double hw = W / 2 - shoulder - 0.09, z0 = belt - 0.28;
        if (x1 > x0) {
            const P c[8] = {P(x0, -hw, z0), P(x1, -hw, z0), P(x1, hw, z0), P(x0, hw, z0), P(x0, -hw, belt + 1), P(x1, -hw, belt + 1), P(x1, hw, belt + 1), P(x0, hw, belt + 1)};
            cutters.emplace_back(ON_BrepBox(c));
        }
    }
    body = cutAway(p, std::move(body), std::move(cutters), pickup ? "wheel arches and the bed" : open ? "wheel arches and the cockpit" : "wheel arches");

    // Panel lines on the surface.
    std::vector<SeamLine> seams;
    const int rows = int(std::lround(p.n("rows")));
    const bool twoDoor = f == "sports" || f == "convertible" || f == "pickup" || rows <= 1 || f == "van";
    const double archF = fa - d / 2 - p.n("arch_gap", 0.05) - 0.1, archR = d / 2 + p.n("arch_gap", 0.05) + 0.1;
    const double doorF = std::min(archF, cowl + 0.05);
    const double hip1 = ax(p.n("first_row"));
    const double doorB = twoDoor ? std::max(hip1 - 0.38, archR + 0.15) : (hip1 - 0.22);
    HouseInputs hin;
    hin.topAt = topAt;
    hin.hbAt = [&](double x) { return hwAt(x) - shAt(x); };
    hin.leanAt = [&](double x) { return lean + glassTaper * smooth01((rf - x) / std::max(0.3, rf - rgb)); };
    hin.cowl = cowl;
    hin.cabinRear = cabinRear;
    std::map<std::string, double> stations;
    if (house) {
        std::vector<SeamLine> none;
        buildGreenhouse(p, A, hin, none, &stations, false);
    }
    if (A.car) doorCuts(seams, sk, out, A, std::max(0.035, p.n("arch_gap", 0.05)), kRocker - 1, kBelt - 1, stations);
    // The bonnet's rear edge just ahead of the windscreen's foot as the greenhouse stands (a wedge line moves it).
    const double bonnetRear = stations.count("F0") ? std::max(cowl, stations.at("F0")) + 0.04 : cowl + 0.04;
    for (bool left : {true, false}) {
        const std::string side = left ? " left" : " right";
        if (house) {
            // Card 67F: the bonnet's shut lines along the fender tops, from the cowl to its front edge over the lamps.
            seamAlong(seams, sk, out, bonnetRear - 0.005, A.bonnetFrontX, kBelt, left, "bonnet edge" + side);
        } else if (!open) {
            seamAcross(seams, sk, out, doorF, kRocker, kRoofEdge, left, "door front edge" + side);
            seamAcross(seams, sk, out, doorB, kRocker, kRoofEdge, left, (twoDoor ? "door rear edge" : "front door rear edge") + side);
            if (!twoDoor) seamAcross(seams, sk, out, std::max(archR + 0.02, doorB - 1.0), kRocker, kRoofEdge, left, "rear door rear edge" + side);
            if (f == "van") seamAcross(seams, sk, out, std::max(archR + 0.05, doorB - 1.0), kRocker, kRoofEdge, left, "sliding door rear edge" + side);
        } else if (!A.car) {
            seamAcross(seams, sk, out, doorF, kRocker, kBelt, left, "door front edge" + side);
            seamAcross(seams, sk, out, doorB, kRocker, kBelt, left, "door rear edge" + side);
        } else {
            seamAlong(seams, sk, out, bonnetRear - 0.005, A.bonnetFrontX, kBelt, left, "bonnet edge" + side);
        }
        // The bonnet's sides run along the shoulder.
        if (!A.car) seamAlong(seams, sk, out, cowl + 0.04, nose - 0.2, kBelt, left, "bonnet edge" + side);
        if (f == "sedan" || open) seamAlong(seams, sk, out, tail + 0.18, rgb - 0.04, kBelt, left, "boot lid edge" + side);
        else if (!pickup) seamAlong(seams, sk, out, tail + 0.12, rr - 0.12, kBelt + 1, left, "tailgate edge" + side);
    }
    seamOverTop(seams, sk, out, A.car ? bonnetRear : cowl + 0.04, kBelt, "bonnet rear edge");
    if (A.car) seamOverTop(seams, sk, out, A.bonnetFrontX, kBelt, "bonnet front edge");
    if (f == "sedan" || open) seamOverTop(seams, sk, out, rgb - 0.04, kBelt, "boot lid front edge");
    else if (!pickup) seamOverTop(seams, sk, out, rr - 0.12, kBelt + 1, "tailgate top edge");
    body = cutGaps(p, std::move(body), seams);

    addPart(p, std::move(body), "shell", "body");
    // Card 67F: an open car's framed windscreen (the package's glass envelope stays hidden).
    if (open && A.car) openScreen(p, A, hwAt(cowl) - shAt(cowl));
    // Card 67F: the greenhouse on the belt with its glass, pillars and the doors' frames.
    if (house) buildGreenhouse(p, A, hin, seams);
    // Glass: the body surface's own patches over the glass envelope.
    if (!open && !house) {
        addTopWindow(p, sk, out, rf + 0.03, cowl - 0.05, kGlassMid, "windscreen");
        // Card 67D: a floating roof (glass_wrap 1): the side glass runs on over the rear pillar to the rear glass's foot
        // and forward over the front pillar: the pillars read as glass, the roof floats.
        const double wrap = std::clamp(p.n("glass_wrap", 0), 0.0, 1.0);
        const double sideFront = cowl + (0.45 - 0.3 * wrap) * (rf - cowl);
        const double sideRear = pickup ? cabBack + 0.05 : rr + (0.55 + 0.45 * wrap) * (rgb - rr) + 0.06 * wrap;
        for (bool left : {true, false}) addWindow(p, sk, out, sideRear, sideFront, kBelt, kRoofEdge, left, left ? "side glass left" : "side glass right");
        if (!pickup && rr - rgb > 0.08) {
            addTopWindow(p, sk, out, rgb + 0.04, rr - 0.03, kGlassMid, "rear glass");
        }
    }
    seamsInto(p, seams);
    // Card 67D: trim lines (chrome strakes, speed lines, a character line) along each side between the wheel arches, on
    // the body surface between the rocker and the shoulder; strake_rise lifts their rear ends.
    if (const int n = std::clamp(int(std::lround(p.n("strakes", 0))), 0, 6); n > 0) {
        const double rise = p.n("strake_rise", 0);
        // Card 67E: strake_long 1 runs the line from behind the front wheel to the tail (over the rear wheel), 2 from the
        // nose to the tail (a full-length line); strake_share sets the one line's height on the side.
        const int span = int(std::lround(p.n("strake_long", 0)));
        double a = d / 2 + p.n("arch_gap", 0.05) + 0.12, b = fa - d / 2 - p.n("arch_gap", 0.05) - 0.12;
        if (span >= 1) a = tail + 0.2;
        if (span >= 2) b = nose - 0.25;
        const double sideH = std::max(0.1, belt - gc);
        for (int k = 0; k < n; ++k) {
            // From high to low: one line sits two thirds up the side, more spread below it.
            const double share = n == 1 ? (p.n("strake_share", 0) > 0 ? p.n("strake_share", 0) : 0.62) : 0.7 - 0.36 * k / (n - 1);
            const double z0 = gc + sideH * share, h = 0.022;
            for (bool left : {true, false})
                addTrim(p, sideLine(sk, out, b, a, z0, z0 + rise, left, kRocker - 1, kBelt), sideLine(sk, out, b, a, z0 + h, z0 + h + rise, left, kRocker - 1, kBelt),
                        std::string(n == 1 ? "trim line" : "trim line " + std::to_string(k + 1)) + (left ? " left" : " right"));
        }
    }
    // Card 67D: tailfins rising from the rear wings: an airfoil-section fin each side over the shoulder, swept back.
    if (const double fin = p.n("fin", 0); fin > 0.01) {
        const double xa = tail + 0.12, xb = std::max(xa + 0.6, std::min(rr, rgb + 0.1));
        const double chord = xb - xa;
        for (int s : {1, -1}) {
            const double y = s * (W / 2 - shoulder - 0.05);
            const double z = std::min(deck, belt + beltRise) - 0.05;  // the root sunk into the rear wing
            auto f = liftingSurface(P(xb, y, z), chord, P(xa + 0.45 * chord, y + s * 0.02, z + 0.05 + fin), 0.3 * chord, V(0, 1, 0), 0.09, 0.07);
            addPart(p, std::move(f), "shell", s > 0 ? "tailfin left" : "tailfin right");
        }
    }
    if (sk.cage) addPart(p, std::unique_ptr<ON_Geometry>(sk.cage.release()), "cage", "body cage", true);
    hideRoles(p, {"body", "glass", "well"});
    if (open && !A.car)  // the windscreen stays: a convertible's only glass
        for (Part& part : p.parts)
            if (part.role == "glass" && part.name == "windscreen") part.hidden = false;
}

// ---------------------------------------------------------------- heavy: soft boxes

void buildHeavy(Package& p)
{
    const double wb = p.n("wheelbase"), fo = p.n("front_overhang"), ro = p.n("rear_overhang");
    const double fa = wb, tail = -ro, nose = wb + fo, W = p.n("width"), gc = p.n("ground_clearance");
    const double belt = p.n("belt"), roof = p.n("roof");
    auto ax = [&](double aft) { return fa - aft; };
    const std::string& f = p.form;
    const double lean = p.n("tumblehome");
    const double rc = p.n("corner", f == "locomotive" ? 0.3 : 0.22);
    double x0 = tail, x1 = nose, zb = gc, zt = roof;
    if (f == "truck") {
        x0 = nose - p.n("cab", 2.0);
        zb = gc + 0.35;
    } else if (f == "locomotive") {
        zb = gc + 0.6;
    }
    const double cowl = ax(p.n("cowl"));
    const double screen = std::clamp(nose - cowl, 0.15, 1.2);  // the windscreen's run
    // The top: the roof, sloping down to the windscreen's foot at the front (and at a locomotive's rear end too).
    Table top{{x0, zt - (f == "locomotive" ? 0.25 : 0.06)}, {x0 + 0.25, zt}, {x1 - screen * 0.75, zt}, {x1, std::max(belt + 0.25, zt - screen * 0.45)}};
    if (f == "locomotive") top = Table{{x0, belt + 0.2}, {x0 + 0.9, zt}, {x1 - 0.9, zt}, {x1, belt + 0.2}};
    if (f == "truck") top = Table{{x0, zt - 0.05}, {x0 + 0.2, zt}, {x1 - 0.5, zt}, {x1, zt - 0.35}};
    const double prN = p.n("plan_round", f == "tram" ? 1.1 : 0.35), prT = p.n("plan_round_rear", f == "tram" ? 1.1 : f == "locomotive" ? 0.35 : 0.2);
    std::vector<double> features = {0.0, fa, x0 + 0.25, x1 - screen * 0.75, x0 + 0.9, x1 - 0.9};
    const auto xs = stationsOf(x0, x1, features, f == "tram" ? 1.6 : f == "bus" ? 1.0 : 0.5, 0.0, 0.16);
    std::vector<Ring> rings;
    for (size_t i = 0; i < xs.size(); ++i) {
        const double x = xs[i];
        const double hw = planHalf(x, x0, x1, W / 2, prN, prT);
        Ring r = boxSection(x, zb, belt, top.at(x), hw, rc, lean);
        if (i == 0 || i + 1 == xs.size()) r = scaled(r, 0.8, 0.86, x);
        else if (i == 1 || i + 2 == xs.size()) r = scaled(r, 0.97, 0.98, x);
        rings.push_back(std::move(r));
    }
    auto mid = [](const Ring& r) { return P(r.x, 0, (r.half.front().y + r.half.back().y) / 2); };
    Skin sk = skinAlongX(rings, mid(rings.front()), mid(rings.back()));
    if (!sk.srf) {
        p.notes.push_back("the body surface could not be made");
        return;
    }
    const int out = outwardOf(*sk.srf, P((x0 + x1) / 2, 0, (zb + zt) / 2));
    std::unique_ptr<ON_Brep> body = solidOf(*sk.srf);
    if (!body) {
        p.notes.push_back("the body surface did not close");
        return;
    }
    if (f == "bus" || f == "truck") body = cutAway(p, std::move(body), archCutters(p, x0, x1), "wheel arches");
    std::vector<SeamLine> seams;
    // Doors: a pair of lines a door (the right side, where people get on; both sides for a tram).
    std::vector<std::pair<double, double>> doors;
    if (f == "bus") doors = {{nose - 1.45, nose - 0.25}, {wb * 0.45 - 0.6, wb * 0.45 + 0.6}};
    else if (f == "tram") {
        const double L = nose - tail;
        for (double t : {0.15, 0.4, 0.65, 0.88}) doors.push_back({tail + L * t - 0.65, tail + L * t + 0.65});
    } else if (f == "truck") doors = {{x0 + 0.25, x0 + 1.25}};
    else if (f == "locomotive") doors = {{x1 - 1.6, x1 - 0.95}, {x0 + 0.95, x0 + 1.6}};
    for (bool left : {false, true}) {
        if (left && f == "bus") break;
        for (auto [a, b] : doors) {
            seamAcross(seams, sk, out, a, 2, kBoxTopCorner, left, std::string("door edge") + (left ? " left" : " right"));
            seamAcross(seams, sk, out, b, 2, kBoxTopCorner, left, std::string("door edge") + (left ? " left" : " right"));
        }
    }
    body = cutGaps(p, std::move(body), seams);
    addPart(p, std::move(body), "shell", f == "truck" ? "cab" : "body");
    // Glass: a band each side above the belt, and the windscreen on the front end.
    for (bool left : {true, false}) {
        const double a = f == "truck" ? x0 + 0.3 : x0 + 0.35, b = f == "truck" ? x1 - screen * 0.75 - 0.05 : x1 - screen * 0.75 - 0.08;
        if (f == "locomotive") {
            addWindow(p, sk, out, x1 - 0.85, x1 - 0.25, kBoxBelt, kBoxTopCorner, left, left ? "cab glass front left" : "cab glass front right");
            addWindow(p, sk, out, x0 + 0.25, x0 + 0.85, kBoxBelt, kBoxTopCorner, left, left ? "cab glass rear left" : "cab glass rear right");
        } else {
            addWindow(p, sk, out, a, b, kBoxBelt, kBoxTopCorner, left, left ? "side glass left" : "side glass right");
        }
    }
    addTopWindow(p, sk, out, x1 - screen * 0.7, x1 + 1, kBoxBelt + 1, "windscreen");
    if (f == "locomotive" || f == "tram") addTopWindow(p, sk, out, x0 - 1, x0 + (f == "tram" ? screen * 0.7 : 0.85), kBoxBelt + 1, "rear windscreen");
    seamsInto(p, seams);
    if (sk.cage) addPart(p, std::unique_ptr<ON_Geometry>(sk.cage.release()), "cage", "body cage", true);
    if (f == "truck") hideRoles(p, {"body", "glass", "well"}, {"cab", "glass", "wheel arch front left", "wheel arch front right"});
    else if (f == "locomotive") hideRoles(p, {"body", "glass"}, {"cab front", "cab rear", "glass front", "glass rear"});
    else hideRoles(p, {"body", "glass", "well"});
}

// ---------------------------------------------------------------- two wheels: a tank and seat, simple

void buildMotorcycle(Package& p)
{
    const double fa = p.n("wheelbase");
    const double x0 = -0.34, x1 = fa - 0.2;
    Table topZ{{x0, 0.86}, {0.0, 0.88}, {0.45, 0.83}, {fa - 0.75, 0.96}, {fa - 0.35, 1.0}, {x1, 0.93}};
    Table botZ{{x0, 0.74}, {0.0, 0.72}, {0.4, 0.6}, {fa - 0.42, 0.6}, {x1, 0.82}};
    Table half{{x0, 0.05}, {0.1, 0.12}, {0.5, 0.15}, {fa - 0.6, 0.19}, {fa - 0.35, 0.15}, {x1, 0.08}};
    const auto xs = stationsOf(x0, x1, {0.0, 0.45, fa - 0.75, fa - 0.35}, 0.14, 0.0, 0.03);
    std::vector<Ring> rings;
    for (size_t i = 0; i < xs.size(); ++i) {
        const double x = xs[i];
        const double zt = topZ.at(x), zb = botZ.at(x);
        Ring r = ovalSection(x, (zt + zb) / 2, half.at(x), (zt - zb) / 2, 8, 0.15);
        if (i == 0 || i + 1 == xs.size()) r = scaled(r, 0.6, 0.7, x);
        rings.push_back(std::move(r));
    }
    auto mid = [](const Ring& r) { return P(r.x, 0, (r.half.front().y + r.half.back().y) / 2); };
    Skin sk = skinAlongX(rings, mid(rings.front()), mid(rings.back()));
    if (!sk.srf) return;
    addPart(p, solidOf(*sk.srf), "shell", "tank and seat");
    std::vector<SeamLine> seams;
    const int out = outwardOf(*sk.srf, P((x0 + x1) / 2, 0, 0.78));
    // The seat's front edge across the top.
    seamOverTop(seams, sk, out, 0.5, 6, "seat front edge");
    seamsInto(p, seams);
    if (sk.cage) addPart(p, std::unique_ptr<ON_Geometry>(sk.cage.release()), "cage", "body cage", true);
}

// ---------------------------------------------------------------- aircraft: fuselage, wings and tail

// An airfoil ring: chord along -x from the leading edge `le`, thickness along `up` (t share of the chord), the trailing
// edge two points close together (a tightened edge). Upper surface first from the trailing edge, round the nose,
// back along the lower.
std::vector<P> airfoilRing(const P& le, double chord, const V& up, double t)
{
    const double xs[] = {1.0, 0.75, 0.5, 0.3, 0.15, 0.05, 0.0};
    auto thick = [&](double x) {
        // A symmetrical section's half thickness (the 4-digit series' polynomial, public).
        return 5 * t * (0.2969 * std::sqrt(x) - 0.1260 * x - 0.3516 * x * x + 0.2843 * x * x * x - 0.1036 * x * x * x * x);
    };
    std::vector<P> ring;
    for (double x : xs) ring.push_back(le + V(-x * chord, 0, 0) + up * (std::max(thick(x), x > 0.99 ? 0.0025 : 0.0) * chord));
    for (int i = int(std::size(xs)) - 2; i >= 1; --i) ring.push_back(le + V(-xs[i] * chord, 0, 0) - up * (thick(xs[i]) * chord));
    ring.push_back(le + V(-chord, 0, 0) - up * (0.0025 * chord));
    return ring;
}

// A lifting surface from root to tip: sections at even steps (so it runs straight), a pole inside the root and a
// rounded tip.
std::unique_ptr<ON_Brep> liftingSurface(const P& rootLE, double rc, const P& tipLE, double tc, const V& up, double tRoot, double tTip)
{
    std::vector<std::vector<P>> rows;
    std::vector<double> along;
    const int n = 4;
    for (int i = 0; i < n; ++i) {
        const double s = double(i) / (n - 1);
        const P le = rootLE + (tipLE - rootLE) * s;
        rows.push_back(airfoilRing(le, rc + (tc - rc) * s, up, tRoot + (tTip - tRoot) * s));
        along.push_back(s);
    }
    auto centre = [](const std::vector<P>& r) {
        P c(0, 0, 0);
        for (const P& q : r) c += q;
        return c / double(r.size());
    };
    const V span = tipLE - rootLE;
    V dir = span;
    dir.Unitize();
    rows.insert(rows.begin(), std::vector<P>{centre(rows.front())});
    rows.push_back({centre(rows.back()) + dir * (0.02 * tc)});
    along.insert(along.begin(), 0.0);
    along.push_back(1.0);
    Skin sk = skinOfRows(rows, 3, along);
    if (!sk.srf) return nullptr;
    return solidOf(*sk.srf);
}

void buildAircraftBody(Package& p)
{
    const std::string& f = p.form;
    if (f == "drone") return;  // its body and arms are its body
    const double L = p.n("length"), D = p.n("fuselage_d"), R = D / 2, gear = p.n("gear");
    const double zc = gear + R;
    // The fuselage: round sections from the tail to the nose (the 67A stations), a cockpit glass patch.
    struct St {
        double x, r, z;
    };
    std::vector<St> st;
    double noseL = 0;
    if (f == "helicopter") {
        const double cabin = p.n("boom", 4.2), br = std::max(0.12, R * 0.16);
        noseL = cabin * 0.35;
        st = {{0.0, br * 0.7, zc + R * 0.45}, {0.3, br * 0.9, zc + R * 0.45}, {(0.3 + L - cabin * 1.2) / 2, br, zc + R * 0.43}, {L - cabin * 1.2, br * 1.1, zc + R * 0.4},
              {L - cabin * 1.05, R * 0.45, zc + R * 0.25}, {L - cabin * 0.85, R * 0.95, zc}, {L - cabin * 0.6, R, zc}, {L - cabin * 0.35, R, zc},
              {L - 0.5, R * 0.8, zc - R * 0.02}, {L - 0.12, R * 0.4, zc - R * 0.08}, {L, R * 0.2, zc - R * 0.1}};
    } else {
        noseL = (f == "light" ? 1.1 : f == "glider" ? 1.3 : 1.7) * D;
        const double tailL = (f == "light" ? 2.8 : f == "glider" ? 4.5 : 3.0) * D;
        const double tailR = f == "glider" ? R * 0.18 : R * 0.22;
        st = {{0.0, tailR, zc + R * 0.6}, {tailL * 0.15, tailR * 1.3, zc + R * 0.55}, {tailL * 0.55, R * 0.62, zc + R * 0.25}, {tailL, R, zc}};
        if (f == "glider") st = {{0.0, tailR, zc + R * 0.6}, {tailL * 0.15, tailR * 1.3, zc + R * 0.5}, {L - 3.2 * D, R * 0.45, zc + R * 0.1}, {L - 2.2 * D, R * 0.95, zc}};
        const double a = st.back().x, b = L - noseL;
        const int k = std::max(1, int(std::ceil((b - a) / std::max(1.0, 1.2 * D))));
        for (int i = 1; i <= k; ++i) st.push_back({a + (b - a) * i / k, R, zc});
        // Card 67D: nose_blunt (0..1) fills the nose out towards a round radial cowl.
        const double bl = std::clamp(p.n("nose_blunt", 0), 0.0, 1.0);
        st.push_back({L - noseL * 0.6, R * (0.92 + 0.08 * bl), zc - R * 0.03 * (1 - bl)});
        st.push_back({L - noseL * 0.25, R * (0.62 + 0.34 * bl), zc - R * 0.12 * (1 - bl)});
        st.push_back({L - noseL * (0.06 - 0.03 * bl), R * (0.28 + 0.6 * bl), zc - R * 0.2 * (1 - bl)});
        st.push_back({L, R * (0.1 + 0.62 * bl), zc - R * 0.24 * (1 - bl)});
    }
    std::vector<Ring> rings;
    for (const St& s : st) rings.push_back(ovalSection(s.x, s.z, s.r, s.r, 8));
    Skin sk = skinAlongX(rings, P(st.front().x, 0, st.front().z), P(st.back().x + 0.002, 0, st.back().z), 4);
    if (!sk.srf) return;
    const int out = outwardOf(*sk.srf, P(L / 2, 0, zc));
    addPart(p, solidOf(*sk.srf), "shell", "fuselage");
    // The cockpit's glass: over the top behind the nose.
    {
        const double a = f == "helicopter" ? L - noseL * 1.6 : L - noseL * 0.72, b = f == "helicopter" ? L - 0.08 : L - noseL * 0.3;
        const int j = f == "helicopter" ? 3 : 6;
        addTopWindow(p, sk, out, a, b, j, "cockpit glass");
    }
    std::vector<SeamLine> seams;
    if (f == "airliner" || f == "bizjet") {
        // The cabin's window line and the forward door.
        const double a = L - noseL * 1.1, b = st[3].x + D * 0.3;
        for (bool left : {true, false}) seamAlong(seams, sk, out, b, a, 5, left, std::string("window line") + (left ? " left" : " right"));
        for (bool left : {true, false}) {
            seamAcross(seams, sk, out, L - noseL * 1.15, 2, 6, left, std::string("door edge") + (left ? " left" : " right"));
            seamAcross(seams, sk, out, L - noseL * 1.15 - 0.9, 2, 6, left, std::string("door edge") + (left ? " left" : " right"));
        }
    }
    seamsInto(p, seams);
    if (sk.cage) addPart(p, std::unique_ptr<ON_Geometry>(sk.cage.release()), "cage", "fuselage cage", true);
    hideRoles(p, {"fuselage"}, {"fuselage"});

    // Lifting surfaces: airfoil sections from the slabs' numbers, the left one built and mirrored.
    ON_Xform mirror;
    mirror.Mirror(P(0, 0, 0), V(0, 1, 0));
    if (f != "helicopter") {
        const double rootLE = L * (1 - p.n("wing_x")), rc = p.n("root_chord"), tc = p.n("tip_chord"), sw = rad(p.n("sweep")), dh = rad(p.n("dihedral"));
        const double zw = zc + p.n("wing_z") * D, half = p.n("span") / 2;
        const P root(rootLE, 0, zw), tip(rootLE - half * std::tan(sw), half, zw + half * std::tan(dh));
        auto left = liftingSurface(root, rc, tip, tc, V(0, 0, 1), 0.13, 0.1);
        if (left) {
            auto right = std::make_unique<ON_Brep>(*left);
            right->Transform(mirror);
            addPart(p, std::move(left), "shell", "wing left");
            addPart(p, std::move(right), "shell", "wing right");
            hideRoles(p, {"wing"});
            // Card 67D: winglets turned up from the tips, swept back, the tip's chord tapering.
            if (const double wl = p.n("winglet", 0); wl > 0.01) {
                const P wRoot = tip + V(-0.05 * tc, -0.02 * tc, 0);
                auto wing = liftingSurface(wRoot, tc * 0.95, wRoot + V(-0.55 * tc, 0.18 * wl, wl), tc * 0.4, V(0, 1, 0), 0.1, 0.08);
                if (wing) {
                    auto other = std::make_unique<ON_Brep>(*wing);
                    other->Transform(mirror);
                    addPart(p, std::move(wing), "shell", "winglet left");
                    addPart(p, std::move(other), "shell", "winglet right");
                }
            }
        }
        const double vh = p.n("vtail_h"), vr = p.n("vtail_root"), vt = p.n("vtail_tip"), ts = rad(p.n("tail_sweep"));
        const double finBase = zc + R * 0.45, finLE = std::min(L * 0.25, vr + 0.05 * L);
        if (auto fin = liftingSurface(P(finLE, 0, finBase - R * 0.3), vr, P(finLE - vh * std::tan(ts), 0, finBase + vh), vt, V(0, 1, 0), 0.1, 0.1)) {
            addPart(p, std::move(fin), "shell", "fin");
            hideRoles(p, {"vtail"});
        }
        const double hs = p.n("htail_span"), hr = p.n("htail_root"), ht = p.n("htail_tip"), hz = p.n("htail_z");
        const double tz = hz > 0.5 ? finBase + vh * hz : zc + R * 0.25;
        const double tLE = hz > 0.5 ? finLE - vh * hz * std::tan(ts) + 0.05 * vr : std::min(L * 0.22, hr + 0.06 * L);
        if (auto tp = liftingSurface(P(tLE, 0, tz), hr, P(tLE - hs / 2 * std::tan(ts), hs / 2, tz), ht, V(0, 0, 1), 0.1, 0.1)) {
            auto right = std::make_unique<ON_Brep>(*tp);
            right->Transform(mirror);
            addPart(p, std::move(tp), "shell", "tailplane left");
            addPart(p, std::move(right), "shell", "tailplane right");
            hideRoles(p, {"htail"});
        }
    }
    // The rotors' blades (no longer a disc hiding the body) are card 67C's (fitParts, after the body).
}

// ---------------------------------------------------------------- boats: the hull from its stations

void buildHull(Package& p)
{
    const std::string& f = p.form;
    const double L = p.n("length"), B = p.n("width"), fb = p.n("freeboard"), dr = p.n("draft"), dead = rad(p.n("deadrise"));
    const double bowShare = p.n("bow_share", 0.4);
    const double transom = f == "sail" ? 0.72 : f == "cargo" ? 0.92 : 0.88;
    const double camber = p.n("crown", 0.02 * B);
    const bool hardChine = f == "speed" || f == "yacht";
    const bool hasRake = p.num.count("stem_rake") > 0;
    const double rake = std::clamp(p.n("stem_rake", 0), 0.0, 1.0), spring = p.n("sheer_spring", 0.15);
    std::vector<Ring> rings;
    const int N = f == "cargo" ? 18 : 14;
    auto stationAt = [&](double t) {
        const double x = t * L;
        double hb;
        const double bowStart = 1 - bowShare;
        if (t <= 0.45) hb = B / 2 * (transom + (1 - transom) * smooth01(t / 0.45));
        else if (t <= bowStart) hb = B / 2;
        else hb = B / 2 * std::max(0.025, std::cos((t - bowStart) / bowShare * kPi / 2));
        double keelZ = -dr * (t > 0.82 ? std::max(0.12, 1 - smooth01((t - 0.82) / 0.18) * 0.88) : 1.0);
        // Card 67D: stem_rake (0 plumb .. 1 a long raked bow): where the keel starts rising and how high the stem's
        // foot ends (above the waterline: the bow overhangs it). Not given: the hull as 67B made it.
        if (hasRake) {
            const double t0 = 0.9 - 0.3 * rake, endZ = -dr * (0.85 - 0.85 * rake) + rake * 0.35 * fb;
            keelZ = t <= t0 ? -dr : -dr + (endZ + dr) * smooth01((t - t0) / (1 - t0));
        }
        const double sheer = fb * (1 + spring * t * t);
        const double chineY = hb * 0.85;
        const double chineZ = std::min(keelZ + std::tan(dead * (t < 0.7 ? 1.0 : 1 + (t - 0.7) * 2)) * chineY, sheer - 0.08 * fb - 0.02);
        Ring r;
        r.x = x;
        auto& h = r.half;
        h.emplace_back(0.0, keelZ);
        h.emplace_back(0.4 * chineY, keelZ + 0.4 * (chineZ - keelZ));
        if (hardChine) {
            h.emplace_back(0.985 * chineY, chineZ - 0.006 * B);  // the chine: tight
            h.emplace_back(chineY + 0.012 * B, chineZ + 0.004 * B);
        } else {
            h.emplace_back(0.9 * chineY, chineZ - 0.02 * B);
            h.emplace_back(chineY + 0.04 * hb, chineZ + 0.06 * (sheer - chineZ));
        }
        h.emplace_back(0.995 * hb, 0.5 * (chineZ + sheer));
        h.emplace_back(hb, sheer - 0.012 * B);  // the sheer: tight
        h.emplace_back(0.985 * hb, sheer);
        const double cam = camber * std::min(1.0, hb / (B / 2));  // the deck crown narrows with the deck
        h.emplace_back(0.55 * hb, sheer + cam * 0.75);
        h.emplace_back(0.0, sheer + cam);
        return r;
    };
    for (int i = 0; i < N; ++i) {
        double t = double(i) / (N - 1);
        t = t * t * (1.6 - 0.6 * t) * 1.0;  // more stations at the bow
        t = std::clamp(t, 0.0, 1.0);
        if (i == 1) t = 0.012;
        rings.push_back(stationAt(t));
    }
    rings.front() = scaled(rings.front(), 0.78, 0.8, 0.0);
    auto mid = [](const Ring& r) { return P(r.x, 0, (r.half.front().y + r.half.back().y) / 2); };
    const Ring& last = rings.back();
    Skin sk = skinAlongX(rings, mid(rings.front()), P(last.x + 0.004 * L, 0, last.half.back().y * 0.6 + last.half.front().y * 0.4), 4);
    if (!sk.srf) return;
    const int out = outwardOf(*sk.srf, P(L / 2, 0, (fb - dr) / 2));
    addPart(p, solidOf(*sk.srf), "shell", "hull");
    std::vector<SeamLine> seams;
    // The boot top: a line along the waterline's height above it.
    for (bool left : {true, false}) seamAlong(seams, sk, out, 0.02 * L, 0.9 * L, 4, left, std::string("boot top") + (left ? " left" : " right"));
    seamsInto(p, seams);
    // Card 67D: plank lines along the topsides (a classic hull), from the chine up to under the sheer.
    if (const int n = std::clamp(int(std::lround(p.n("planks", 0))), 0, 10); n > 0)
        for (int k = 1; k <= n; ++k) {
            const double share = double(k) / (n + 1);
            for (bool left : {true, false}) {
                // An iso-curve between the chine (ring point 3) and the sheer (5): it follows the sheer's spring.
                const double v0 = sk.vOf(3, left), v1 = sk.vOf(5, left), v = v0 + share * (v1 - v0), dv = 0.06 * (v1 - v0) / (n + 1);
                const ON_Interval along(sk.uOfX(0.03 * L), sk.uOfX(0.9 * L));
                addTrim(p, isoOf(*sk.srf, 0, v, along, 0.003, out), isoOf(*sk.srf, 0, v + dv, along, 0.003, out), "plank " + std::to_string(k) + (left ? " left" : " right"));
            }
        }
    if (sk.cage) addPart(p, std::unique_ptr<ON_Geometry>(sk.cage.release()), "cage", "hull cage", true);
    hideRoles(p, {"hull"});
}

}  // namespace

std::unique_ptr<ON_Brep> conformalSlab(const std::vector<std::vector<ON_3dPoint>>& grid, const std::vector<std::vector<ON_3dVector>>& normals, double below,
                                       double above)
{
    const size_t nu = grid.size();
    if (nu < 2 || normals.size() != nu) return nullptr;
    const size_t nv = grid[0].size();
    if (nv < 2) return nullptr;
    std::vector<std::vector<P>> rows;
    std::vector<double> along;
    auto centre = [&](size_t i) {
        P c(0, 0, 0);
        for (const P& q : grid[i]) c += q / double(grid[i].size());
        return c;
    };
    const P c0 = centre(0), c1 = centre(1), cn = centre(nu - 1), cm = centre(nu - 2);
    rows.push_back({c0 + (c0 - c1) * 0.25});
    along.push_back(0);
    for (size_t i = 0; i < nu; ++i) {
        if (grid[i].size() != nv || normals[i].size() != nv) return nullptr;
        std::vector<P> ring;
        for (size_t j = 0; j < nv; ++j) {
            V n = normals[i][j];
            n.Unitize();
            ring.push_back(grid[i][j] + n * above);
        }
        for (size_t j = nv; j-- > 0;) {
            V n = normals[i][j];
            n.Unitize();
            ring.push_back(grid[i][j] - n * below);
        }
        rows.push_back(ring);
        along.push_back(double(i + 1));
    }
    rows.push_back({cn + (cn - cm) * 0.25});
    along.push_back(double(nu + 1));
    Skin sk = skinOfRows(rows, 1, along);
    if (!sk.srf) return nullptr;
    return solidOf(*sk.srf);
}

void buildBody(Package& p)
{
    if (p.n("body", 1) < 0.5) return;
    if (p.family == "car") buildCar(p);
    else if (p.family == "heavy") buildHeavy(p);
    else if (p.form == "motorcycle") buildMotorcycle(p);
    else if (p.family == "aircraft") buildAircraftBody(p);
    else if (p.family == "boat") buildHull(p);
}

}  // namespace dn::vehicle
