// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C7: the kinds of column (ColumnKinds.h). Shafts are plain cylinders; a round flared head is a smooth revolve
// with a plate; square heads, umbrella canopies (round ones as 32-sided rings) and stacks of rings are planar-faced
// solids built from a closed mesh; arms are cylinders; ribs are prisms of an arched profile.
#include "core/arch/ColumnKinds.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

#include "core/arch/BuildingRules.h"

namespace dn::arch::columns {

namespace {

ON_3dPoint P3(const ON_2dPoint& p, double z) { return ON_3dPoint(p.x, p.y, z); }

void appendOwned(ON_Brep& to, ON_Brep* b)
{
    if (!b) return;
    to.Append(*b);
    delete b;
}

// A cylinder from `from` along d (its length), radius r, capped: a closed solid.
void appendCylinder(ON_Brep& to, const ON_3dPoint& from, const ON_3dVector& d, double r)
{
    const double L = d.Length();
    if (!(L > 0) || !(r > 0)) return;
    ON_3dVector a = d / L;
    ON_Cylinder cy(ON_Circle(ON_Plane(from, a), r), L);
    appendOwned(to, ON_BrepCylinder(cy, true, true));
}

// A stack of rings round p (each {half size along u, half size along v, z}), square (4 corners) or round (`sides`
// points on the ellipse), the first and last closed by caps: a closed solid of planar faces. The rings go round the
// solid's section counterclockwise (seen with r to the right and z up, the solid on the left), so faces look out.
ON_Brep* ringStack(const std::vector<std::array<double, 3>>& rings, const ON_2dPoint& p, ON_2dVector u, bool square, int sides)
{
    if (rings.size() < 2) return nullptr;
    u.Unitize();
    const ON_2dVector v(-u.y, u.x);
    const int k = square ? 4 : std::max(8, sides);
    const int nr = int(rings.size());
    ON_Mesh mesh(nr * k * 2 + 2 * k, nr * k + 2, false, false);
    for (int i = 0; i < nr; ++i)
        for (int j = 0; j < k; ++j) {
            const double a = square ? ON_PI / 4 + j * ON_PI / 2 : 2 * ON_PI * j / k;
            const double c = square ? (std::cos(a) > 0 ? 1 : -1) : std::cos(a), s = square ? (std::sin(a) > 0 ? 1 : -1) : std::sin(a);
            const ON_2dPoint q = p + u * (rings[size_t(i)][0] * c) + v * (rings[size_t(i)][1] * s);
            mesh.SetVertex(i * k + j, P3(q, rings[size_t(i)][2]));
        }
    int f = 0;
    for (int i = 0; i + 1 < nr; ++i)
        for (int j = 0; j < k; ++j) {
            const int j1 = (j + 1) % k;
            mesh.SetQuad(f++, i * k + j, i * k + j1, (i + 1) * k + j1, (i + 1) * k + j);
        }
    const int last = (nr - 1) * k;
    if (square) {
        mesh.SetQuad(f++, 3, 2, 1, 0);
        mesh.SetQuad(f++, last, last + 1, last + 2, last + 3);
    } else {
        const int cb = nr * k, ct = nr * k + 1;
        mesh.SetVertex(cb, P3(p, rings.front()[2]));
        mesh.SetVertex(ct, P3(p, rings.back()[2]));
        for (int j = 0; j < k; ++j) {
            const int j1 = (j + 1) % k;
            mesh.SetTriangle(f++, cb, j1, j);
            mesh.SetTriangle(f++, ct, last + j, last + j1);
        }
    }
    mesh.m_F.SetCount(f);
    ON_Brep* b = ON_BrepFromMesh(mesh.Topology(), true);
    if (!b) return nullptr;
    // the mesh's brep leaves its tolerances unset: its edges are exact (shared straight lines)
    for (int i = 0; i < b->m_E.Count(); ++i) b->m_E[i].m_tolerance = 0;
    for (int i = 0; i < b->m_V.Count(); ++i) b->m_V[i].m_tolerance = 0;
    for (int i = 0; i < b->m_T.Count(); ++i) b->m_T[i].m_tolerance[0] = b->m_T[i].m_tolerance[1] = 0;
    if (!b->IsValid()) {
        delete b;
        return nullptr;
    }
    if (b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return b;
}

// A smooth flare revolved round p: from radius r0 at z0, rising along the shaft and turning out to radius r1 at zc
// (a quadratic curve: upright at its foot, level at its rim), capped at both ends.
ON_Brep* flareRevolve(const ON_2dPoint& p, const ON_2dVector& u, double r0, double z0, double r1, double zc)
{
    ON_2dVector d = u;
    d.Unitize();
    auto at = [&](double r, double z) { return P3(p + d * r, z); };
    ON_BezierCurve bz(3, false, 3);
    bz.SetCV(0, at(r0, z0));
    bz.SetCV(1, at(r0, zc));
    bz.SetCV(2, at(r1, zc));
    auto* nc = new ON_NurbsCurve();
    if (!bz.GetNurbForm(*nc)) {
        delete nc;
        return nullptr;
    }
    auto* rs = new ON_RevSurface();
    rs->m_curve = nc;
    rs->m_axis = ON_Line(P3(p, z0), P3(p, zc));
    rs->m_angle.Set(0, 2 * ON_PI);
    rs->m_t = rs->m_angle;
    ON_RevSurface* keep = rs;
    ON_Brep* b = ON_BrepRevSurface(keep, true, true);
    if (!b) {
        delete rs;
        return nullptr;
    }
    if (!b->IsValid()) {
        delete b;
        return nullptr;
    }
    if (b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return b;
}

// The flare's radius at t (0 foot, 1 rim) and its height, on the same quadratic curve the revolve uses.
std::array<double, 2> flareAt(double t, double r0, double z0, double r1, double zc)
{
    const double a = (1 - t) * (1 - t), b = 2 * t * (1 - t), c = t * t;
    return {a * r0 + b * r0 + c * r1, a * z0 + b * zc + c * zc};
}

// The arch's height at s across a span of L (0 at both springings, 1 at the crown): pointed (two arcs, each centred at
// the other springing, scaled to the rise) or round (half an ellipse).
double archAt(double s, double L, bool pointed)
{
    if (!(L > 0)) return 0;
    const double h = std::min(s, L - s) / L;  // 0..0.5
    if (pointed) return std::sqrt(std::max(0.0, 1 - (1 - h) * (1 - h))) / (std::sqrt(3.0) / 2);
    const double t = 1 - 2 * h;  // 1 at the springing, 0 at the crown
    return std::sqrt(std::max(0.0, 1 - t * t));
}

}  // namespace

bool readKind(const std::string& word, Kind& out)
{
    std::string w;
    for (char c : word) w += char(std::tolower(static_cast<unsigned char>(c)));
    static const std::map<std::string, Kind> words = {
        {"straight", Kind::Straight}, {"round", Kind::Straight},      {"plain", Kind::Straight},      {"直柱", Kind::Straight},
        {"flared", Kind::Flared},     {"mushroom", Kind::Flared},     {"trumpet", Kind::Flared},      {"蘑菇", Kind::Flared},
        {"喇叭", Kind::Flared},        {"张开", Kind::Flared},          {"umbrella", Kind::Umbrella},   {"umbrella_shell", Kind::Umbrella},
        {"伞", Kind::Umbrella},        {"伞柱", Kind::Umbrella},        {"branching", Kind::Branching}, {"tree", Kind::Branching},
        {"branched", Kind::Branching}, {"分叉", Kind::Branching},       {"树", Kind::Branching},         {"树形", Kind::Branching},
        {"arched", Kind::Arched},     {"four_arches", Kind::Arched},  {"arches", Kind::Arched},       {"拱", Kind::Arched},
        {"四道拱", Kind::Arched}};
    const auto it = words.find(w);
    if (it == words.end()) return false;
    out = it->second;
    return true;
}

const char* kindName(Kind k)
{
    switch (k) {
    case Kind::Straight: return "straight";
    case Kind::Flared: return "flared";
    case Kind::Umbrella: return "umbrella";
    case Kind::Branching: return "branching";
    case Kind::Arched: return "arched";
    }
    return "straight";
}

const char* kindWords() { return "straight, flared, umbrella, branching or arched"; }

double shaftTop(const Spec& s, double z0, double z1)
{
    if (s.kind == Kind::Straight) return z1;
    return std::max(z0 + 0.15 * (z1 - z0), z1 - s.depth);
}

bool column(const Spec& s, const ON_2dPoint& p, double z0, double z1, const ON_2dVector& u0, ON_Brep& shafts, ON_Brep& heads, std::string& why)
{
    if (!(z1 > z0) || !(s.shaft > 0)) return why = "the column has no height or no shaft", false;
    ON_2dVector u = u0;
    if (!u.Unitize()) u = ON_2dVector(1, 0);
    const ON_2dVector v(-u.y, u.x);
    const double rs = s.shaft / 2, zt = shaftTop(s, z0, z1);
    appendCylinder(shafts, P3(p, z0), ON_3dVector(0, 0, zt - z0), rs);
    const double au = std::max(rs, s.spanU / 2), av = std::max(rs, s.spanV / 2), ar = std::min(au, av);
    switch (s.kind) {
    case Kind::Straight: return true;
    case Kind::Arched: return true;  // its head is its ribs
    case Kind::Flared: {
        const double plate = std::clamp(s.plate, 0.0, 0.5 * (z1 - zt)), zc = z1 - plate;
        if (!(zc > zt)) return why = "the flare has no height", false;
        if (!s.square) {
            ON_Brep* f = flareRevolve(p, u, rs, zt, ar, zc);
            if (!f) return why = "the flared head could not be made", false;
            appendOwned(heads, f);
            if (plate > 0) appendCylinder(heads, P3(p, zc), ON_3dVector(0, 0, plate), ar);
            return true;
        }
        std::vector<std::array<double, 3>> rings;
        const int steps = 6;
        for (int i = 0; i <= steps; ++i) {
            // the same curve as the round flare's: out by t^2 of the way, up by 1 - (1 - t)^2
            const double t = double(i) / steps, out = flareAt(t, 0, zt, 1, zc)[0], z = flareAt(t, 0, zt, 1, zc)[1];
            rings.push_back({rs + (au - rs) * out, rs + (av - rs) * out, z});
        }
        if (plate > 0) rings.push_back({au, av, z1});
        ON_Brep* f = ringStack(rings, p, u, true, 4);
        if (!f) return why = "the square head could not be made", false;
        appendOwned(heads, f);
        return true;
    }
    case Kind::Umbrella: {
        // an upturned canopy: its underside from the neck up to the rim, the rim `plate` thick, its top falling back in
        // to a shallow bowl over the neck
        const double t = std::clamp(s.plate, 0.05 * (z1 - zt), 0.6 * (z1 - zt));
        const double rn = rs * 1.15, rin = std::max(0.3 * rs, rn - t);
        const double zn = zt;
        if (!(z1 - t > zn)) return why = "the canopy has no depth", false;
        std::vector<std::array<double, 3>> rings = {{rn, rn, zn}, {s.square ? au : ar, s.square ? av : ar, z1 - t}, {s.square ? au : ar, s.square ? av : ar, z1}, {rin, rin, zn + 1.5 * t}};
        if (zn + 1.5 * t >= z1 - 0.2 * t) rings.back()[2] = 0.5 * (zn + z1);
        ON_Brep* c = ringStack(rings, p, u, s.square, 32);
        if (!c) return why = "the canopy could not be made", false;
        appendOwned(heads, c);
        return true;
    }
    case Kind::Branching: {
        const int n = std::clamp(s.branches, 3, 6);
        const double ra = std::max(0.02 * (z1 - z0), (s.arm > 0 ? s.arm : 0.6 * s.shaft) / 2);
        // arms turned between the grid's lines (4: to the corners of the cell's middle square), their tips inside the
        // cell: never past the head's half spans
        for (int k = 0; k < n; ++k) {
            const double a = (n == 4 ? ON_PI / 4 : ON_PI / 2) + 2 * ON_PI * k / n;
            const double cu = std::cos(a), cv = std::sin(a);
            // out to the head's rectangle (half spans au, av) in the arm's direction, its radius inside it
            double R = 1e300;
            if (std::fabs(cu) > 1e-9) R = std::min(R, (au - ra) / std::fabs(cu));
            if (std::fabs(cv) > 1e-9) R = std::min(R, (av - ra) / std::fabs(cv));
            R = std::max(R, 2 * ra);
            const ON_2dPoint tip = p + u * (R * cu) + v * (R * cv);
            const ON_3dPoint node = P3(p, zt);
            appendCylinder(heads, node, P3(tip, z1) - node, ra);
        }
        return true;
    }
    }
    return true;
}

void rib(const Spec& s, const ON_2dPoint& a, const ON_2dPoint& c, double z1, ON_Brep& ribs)
{
    ON_2dVector d = c - a;
    const double L = d.Length();
    if (!(L > 0)) return;
    d = d / L;
    const ON_2dVector n(-d.y, d.x);
    const double w = s.rib > 0 ? s.rib : s.shaft;
    const double zs = z1 - s.depth, crown = std::clamp(s.plate, 0.05 * s.depth, 0.5 * s.depth);
    const double rs = std::min(s.shaft / 2, 0.2 * L), span = L - 2 * rs, rise = z1 - crown - zs;
    if (!(span > 0) || !(rise > 0)) return;
    std::vector<dn::arch::building::Pt> prof;
    prof.emplace_back(0, zs);
    const int steps = 24;
    for (int i = 0; i <= steps; ++i) {
        const double sAt = span * i / steps;
        prof.emplace_back(rs + sAt, zs + rise * archAt(sAt, span, s.pointed));
    }
    prof.emplace_back(L, zs);
    prof.emplace_back(L, z1);
    prof.emplace_back(0, z1);
    const ON_2dPoint o = a - n * (w / 2);
    ON_Plane pl(ON_3dPoint(o.x, o.y, 0), ON_3dVector(d.x, d.y, 0), ON_3dVector::ZAxis);
    dn::arch::building::appendPrism(ribs, pl, prof, {}, ON_3dVector(n.x, n.y, 0) * w);
}

bool closedSolids(const ON_Brep& b)
{
    if (!b.IsValid() || b.m_F.Count() == 0) return false;
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].m_ti.Count() != 2) return false;
    return true;
}

}  // namespace dn::arch::columns
