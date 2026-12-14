// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/arch/FacadeWalls.h"

#include <algorithm>
#include <cmath>

#include "core/Tr.h"

namespace dn::arch::frombuilding {

namespace {

using Ring = std::vector<ON_2dPoint>;

// The ring with the building on its left (the outer one counterclockwise, a courtyard clockwise), no repeated points, and
// none in the middle of a straight side.
Ring clean(Ring r, bool hole, double tol)
{
    if ((dn::urban::signedArea(r) < 0) != hole) std::reverse(r.begin(), r.end());
    for (bool again = true; again && r.size() > 3;) {
        again = false;
        for (size_t i = 0; i < r.size() && r.size() > 3; ++i) {
            const ON_2dPoint &p = r[(i + r.size() - 1) % r.size()], &q = r[i], &n = r[(i + 1) % r.size()];
            const ON_2dVector u = n - p;
            const double L = u.Length();
            const double off = L > tol ? std::abs(u.x * (q.y - p.y) - u.y * (q.x - p.x)) / L : 0;
            if (q.DistanceTo(p) <= tol || (off <= tol && (q - p) * (n - q) > 0)) {
                r.erase(r.begin() + long(i));
                again = true;
                break;
            }
        }
    }
    return r;
}

// A loop's corners (s along the wall, z), none in the middle of a side. False: one of its sides is curved.
bool corners(const ON_BrepFace& f, const ON_BrepLoop& loop, const ON_2dPoint& a, const ON_2dVector& u, double tol, Ring& out)
{
    out.clear();
    const ON_Surface* s = f.SurfaceOf();
    for (int i = 0; s && i < loop.TrimCount(); ++i) {
        const ON_BrepTrim* t = loop.Trim(i);
        const ON_BrepEdge* e = t ? t->Edge() : nullptr;
        if (!e || !e->IsLinear(tol)) return false;
        const ON_3dPoint uv = t->PointAtStart(), p = s->PointAt(uv.x, uv.y);
        out.emplace_back((ON_2dPoint(p.x, p.y) - a) * u, p.z);
    }
    if (out.size() < 4) return false;
    out = clean(out, false, tol);
    return out.size() >= 4;
}

}  // namespace

std::vector<FacadeWall> readFacades(const dn::urban::Region& plan, const std::vector<const ON_Brep*>& solids, double M, double tol, std::string& why)
{
    std::vector<FacadeWall> out;
    const double near = std::max(10 * tol, 0.005 * M);
    std::vector<Ring> rings{clean(plan.outer, false, tol)};
    for (const Ring& h : plan.holes) rings.push_back(clean(h, true, tol));
    auto fail = [&](const std::string& w) {
        why = w;
        return std::vector<FacadeWall>{};
    };
    size_t sides = 0;
    for (const Ring& r : rings) sides += r.size();
    if (sides < 3) return fail(tr("no plan"));
    if (sides > 24) return fail(tr("more than 24 sides (a curved or finely stepped facade)"));
    struct Flat {
        const ON_BrepFace* f;
        ON_3dPoint c;
        ON_3dVector n;
        int solid;
        double wide;
    };
    std::vector<Flat> flats;
    for (size_t k = 0; k < solids.size(); ++k)
        for (int i = 0; i < solids[k]->m_F.Count(); ++i) {
            const ON_BrepFace& f = solids[k]->m_F[i];
            ON_Plane pl;
            if (!f.IsPlanar(&pl, near)) continue;
            ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
            if (f.m_bRev) n = -n;
            if (std::abs(n.z) < 1e-3) {
                const ON_BoundingBox bb = f.BoundingBox();
                flats.push_back({&f, bb.Center(), n, int(k), std::hypot(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y)});
            }
        }
    for (const Ring& r : rings)
        for (size_t i = 0; i < r.size(); ++i) {
            const ON_2dPoint a = r[i], b = r[(i + 1) % r.size()];
            ON_2dVector u = b - a;
            const double L = u.Length();
            u = u / L;
            const ON_3dVector N(u.y, -u.x, 0);  // outward
            // The widest face there: the next side's wall shows its end beside it (0.3 m, the wall's thickness).
            const Flat *on = nullptr, *next = nullptr;
            for (const Flat& f : flats) {
                const ON_2dVector d(f.c.x - a.x, f.c.y - a.y);
                if (f.n * N < 0.9999 || std::abs(d.x * N.x + d.y * N.y) > near || d * u < 0 || d * u > L) continue;
                if (!on || f.wide > on->wide) next = on, on = &f;
                else if (!next || f.wide > next->wide) next = &f;
            }
            if (next && next->wide > 0.8 * M) return fail(tr("a side's wall is in several parts"));
            if (!on) return fail(tr("a side has no flat upright wall on the storey's plan"));
            FacadeWall w;
            w.a = a, w.b = b, w.solid = on->solid;
            for (const Flat& f : flats) {  // its inner face: of the same solid, looking the other way, beside the wall's middle
                if (f.solid != on->solid || f.n * N > -0.9999 || f.wide < 0.5 * on->wide) continue;
                const double in = -((f.c.x - a.x) * N.x + (f.c.y - a.y) * N.y);
                if (in > near && in < 1.5 * M && (w.thickness == 0 || in < w.thickness)) w.thickness = in;
            }
            Ring c;
            for (int li = 0; li < on->f->LoopCount(); ++li) {
                const ON_BrepLoop* loop = on->f->Loop(li);
                if (!loop) continue;
                if (!corners(*on->f, *loop, a, u, tol, c)) return fail(tr("arched or curved openings"));
                double s0 = 1e300, s1 = -1e300, z0 = 1e300, z1 = -1e300;
                for (const auto& p : c) s0 = std::min(s0, p.x), s1 = std::max(s1, p.x), z0 = std::min(z0, p.y), z1 = std::max(z1, p.y);
                for (size_t k = 0; k < c.size(); ++k) {
                    const ON_2dVector e = c[(k + 1) % c.size()] - c[k];
                    if (std::min(std::abs(e.x), std::abs(e.y)) > near) return fail(tr("openings that are not upright rectangles"));
                }
                if (loop->m_type == ON_BrepLoop::inner) {
                    if (c.size() != 4) return fail(tr("openings that are not upright rectangles"));
                    w.openings.push_back({s0, s1, z0, z1});
                    continue;
                }
                // The wall's own outline: the whole side, with openings down to its foot as notches in its bottom.
                if (std::abs(s0) > near || std::abs(s1 - L) > near) return fail(tr("a side's wall stops short of its corners"));
                w.z0 = z0, w.z1 = z1;
                double top = 0, foot = 0, heads = 0;
                for (size_t k = 0; k < c.size(); ++k) {
                    const ON_2dPoint p = c[k], q = c[(k + 1) % c.size()];
                    if (std::abs(p.y - q.y) > near) continue;
                    const double len = std::abs(q.x - p.x);
                    if (std::abs(p.y - z1) <= near) top += len;
                    else if (std::abs(p.y - z0) <= near) foot += len;
                    else {
                        heads += len;
                        w.openings.push_back({std::min(p.x, q.x), std::max(p.x, q.x), z0, p.y});
                    }
                }
                if (std::abs(top - L) > near || std::abs(foot + heads - L) > 4 * near) return fail(tr("openings that are not upright rectangles"));
            }
            std::sort(w.openings.begin(), w.openings.end(), [](const FacadeOpening& x, const FacadeOpening& y) { return x.s0 < y.s0; });
            for (const FacadeOpening& o : w.openings)
                if (o.s0 < 0.02 * M || o.s1 > L - 0.02 * M) return fail(tr("windows round its corners"));
            if (!out.empty() && (std::abs(w.z0 - out[0].z0) > near || std::abs(w.z1 - out[0].z1) > near)) return fail(tr("walls of different heights"));
            out.push_back(std::move(w));
        }
    return out;
}

}  // namespace dn::arch::frombuilding
