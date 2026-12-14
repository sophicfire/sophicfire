// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtendSrf.h"

#include <cmath>

namespace dn {

namespace {

struct Side {
    int dir = 0;       // the direction the surface grows in
    bool atMin = true; // past the start of that direction
    bool ok = false;
};

Side sideOf(const ON_Brep& b, int edge)
{
    Side s;
    if (edge < 0 || edge >= b.m_E.Count() || b.m_E[edge].m_ti.Count() < 1) return s;
    switch (b.m_T[b.m_E[edge].m_ti[0]].m_iso) {
    case ON_Surface::W_iso: s = {0, true, true}; break;
    case ON_Surface::E_iso: s = {0, false, true}; break;
    case ON_Surface::S_iso: s = {1, true, true}; break;
    case ON_Surface::N_iso: s = {1, false, true}; break;
    default: break;
    }
    return s;
}

// The surface with `amount` more of its domain past the side.
std::unique_ptr<ON_Surface> extended(const ON_Surface& s, const Side& side, double amount)
{
    const ON_Interval d = s.Domain(side.dir);
    const ON_Interval wanted = side.atMin ? ON_Interval(d.Min() - amount, d.Max()) : ON_Interval(d.Min(), d.Max() + amount);
    std::unique_ptr<ON_Surface> g(s.DuplicateSurface());
    if (g->Extend(side.dir, wanted)) return g;
    auto n = std::make_unique<ON_NurbsSurface>();  // a NURBS form can grow when the original kind cannot
    if (!s.GetNurbForm(*n) || !n->Extend(side.dir, wanted)) return nullptr;
    return n;
}

ON_3dVector along(const ON_Surface& s, int dir, double t, double c)
{
    ON_3dPoint p;
    ON_3dVector du, dv;
    if (dir == 0) s.Ev1Der(t, c, p, du, dv);
    else s.Ev1Der(c, t, p, du, dv);
    return dir == 0 ? du : dv;
}

// Length along `dir`, at the other direction's `c`, between two parameters.
double lengthAlong(const ON_Surface& s, int dir, double t0, double t1, double c)
{
    static const double x[5] = {0, -0.5384693101056831, 0.5384693101056831, -0.9061798459386640, 0.9061798459386640};
    static const double w[5] = {0.5688888888888889, 0.4786286704993665, 0.4786286704993665, 0.2369268850561891, 0.2369268850561891};
    const int pieces = 32;
    const double step = (t1 - t0) / pieces;
    double len = 0;
    for (int p = 0; p < pieces; ++p) {
        const double h = 0.5 * step, m = t0 + (p + 0.5) * step;
        for (int k = 0; k < 5; ++k) len += std::abs(w[k] * h) * along(s, dir, m + h * x[k], c).Length();
    }
    return len;
}

}  // namespace

std::string extendRefusal(const ON_Brep& b, int edge)
{
    if (b.m_F.Count() != 1) return "A polysurface's edge cannot be extended: Explode it first.";
    if (!b.IsSurface()) return "Trimmed surfaces cannot be extended yet.";
    if (edge < 0 || edge >= b.m_E.Count()) return "Pick an edge of a surface.";
    const ON_BrepEdge& e = b.m_E[edge];
    if (e.m_ti.Count() != 1) return "A seam cannot be extended.";
    const Side side = sideOf(b, edge);
    if (!side.ok) return "This edge cannot be extended.";
    if (b.m_F[0].IsClosed(side.dir)) return "The surface is closed that way, so it cannot be extended.";
    return {};
}

ON_3dPoint extendEdgeMiddle(const ON_Brep& b, int edge)
{
    const Side side = sideOf(b, edge);
    const ON_BrepFace& f = b.m_F[0];
    if (!side.ok) return ON_3dPoint::UnsetPoint;
    const ON_Interval d = f.Domain(side.dir), other = f.Domain(1 - side.dir);
    const double t = side.atMin ? d.Min() : d.Max(), c = other.Mid();
    return side.dir == 0 ? f.PointAt(t, c) : f.PointAt(c, t);
}

std::unique_ptr<ON_Brep> extendSurface(const ON_Brep& b, int edge, double distance, std::string& why)
{
    why = extendRefusal(b, edge);
    if (!why.empty()) return nullptr;
    if (distance <= 0) {
        why = "The distance must be greater than zero.";
        return nullptr;
    }
    const Side side = sideOf(b, edge);
    const ON_BrepFace& f = b.m_F[0];
    const ON_Surface& s = *f.SurfaceOf();
    const ON_Interval d = s.Domain(side.dir);
    const double from = side.atMin ? d.Min() : d.Max(), c = s.Domain(1 - side.dir).Mid();
    double speed = along(s, side.dir, from, c).Length();
    if (speed <= 0) {
        why = "This edge cannot be extended.";
        return nullptr;
    }
    // How much more domain gives the distance: Newton on the length along the surface.
    double amount = distance / speed;
    std::unique_ptr<ON_Surface> g;
    for (int i = 0; i < 40; ++i) {
        g = extended(s, side, amount);
        if (!g) {
            why = "This surface cannot be extended.";
            return nullptr;
        }
        const double to = side.atMin ? from - amount : from + amount;
        const double len = lengthAlong(*g, side.dir, std::min(from, to), std::max(from, to), c);
        if (std::abs(len - distance) <= 1e-9 * (1 + distance)) break;
        speed = along(*g, side.dir, to, c).Length();
        if (speed <= 0) break;
        amount = std::max(amount + (distance - len) / speed, 0.05 * amount);
    }
    const auto* wasRev = ON_RevSurface::Cast(&s);
    if (const auto* rev = ON_RevSurface::Cast(g.get());
        rev && wasRev && wasRev->m_angle.Length() < 2 * ON_PI - 1e-9 && rev->m_angle.Length() >= 2 * ON_PI - 1e-9) {
        why = "That would turn the surface past a full circle.";
        return nullptr;
    }
    auto out = std::make_unique<ON_Brep>();
    ON_Surface* made = g.release();
    if (!out->Create(made)) {
        delete made;
        why = "The extended surface is not valid.";
        return nullptr;
    }
    if (f.m_bRev) out->Flip();
    if (!out->IsValid()) {
        why = "The extended surface is not valid.";
        return nullptr;
    }
    return out;
}

}  // namespace dn
