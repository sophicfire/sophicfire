// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SplitIso.h"

#include <algorithm>
#include <cmath>

#include "core/Cutting.h"

namespace dn {

namespace {

// A loop's trims sampled into a closed polygon in (u, v).
std::vector<ON_2dPoint> loopPolygon(const ON_Brep& b, const ON_BrepLoop& loop)
{
    std::vector<ON_2dPoint> poly;
    for (int ti = 0; ti < loop.m_ti.Count(); ++ti) {
        const ON_BrepTrim& t = b.m_T[loop.m_ti[ti]];
        const ON_Interval d = t.Domain();
        const int n = 32 * std::max(1, t.SpanCount());
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint p = t.PointAt(d.ParameterAt(double(i) / n));
            poly.emplace_back(p.x, p.y);
        }
    }
    return poly;
}

bool insideLoops(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& q)
{
    bool in = false;
    for (const auto& poly : loops)
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
            if ((poly[i].y > q.y) != (poly[j].y > q.y) &&
                q.x < (poly[j].x - poly[i].x) * (q.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
                in = !in;
    return in;
}

ON_2dPoint uvOn(const IsoLine& line, double t) { return line.dir == 0 ? ON_2dPoint(line.value, t) : ON_2dPoint(t, line.value); }

std::unique_ptr<ON_Brep> brepOf(ON_NurbsSurface* s, bool reversed)
{
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* srf = s;
    if (!b->Create(srf)) {
        delete srf;
        return nullptr;
    }
    if (reversed) b->Flip();
    return b;
}

// An untrimmed single surface cut along the lines: untrimmed pieces (closed directions: the first cut
// moves the seam there, further cuts divide).
std::vector<std::unique_ptr<ON_Brep>> splitUntrimmed(const ON_BrepFace& f, const std::vector<IsoLine>& lines)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const ON_Surface* s = f.SurfaceOf();
    ON_NurbsSurface ns;
    if (!s || !s->GetNurbForm(ns)) return out;
    const ON_Interval d0 = s->Domain(0), d1 = s->Domain(1);
    // The cut values per direction, in the NURBS form's parameters.
    std::vector<double> at[2];
    for (const IsoLine& l : lines) {
        double u = l.dir == 0 ? l.value : d0.Mid(), v = l.dir == 1 ? l.value : d1.Mid();
        double nu = u, nv = v;
        s->GetNurbFormParameterFromSurfaceParameter(u, v, &nu, &nv);
        at[l.dir].push_back(l.dir == 0 ? nu : nv);
    }
    std::vector<ON_NurbsSurface> pieces{ns};
    for (int dir = 0; dir < 2; ++dir) {
        std::vector<double>& cuts = at[dir];
        std::sort(cuts.begin(), cuts.end());
        if (cuts.empty()) continue;
        std::vector<ON_NurbsSurface> next;
        for (ON_NurbsSurface& p : pieces) {
            ON_Interval dom = p.Domain(dir);
            const double eps = 1e-9 * dom.Length();
            const bool closed = p.IsClosed(dir);
            std::vector<double> c;
            for (double t : cuts) {
                if (closed && (t <= dom.Min() + eps || t >= dom.Max() - eps)) t = dom.Min();  // on the seam
                else if (t <= dom.Min() + eps || t >= dom.Max() - eps) continue;
                if (c.empty() || std::abs(t - c.back()) > eps) c.push_back(t);
            }
            std::sort(c.begin(), c.end());
            c.erase(std::unique(c.begin(), c.end(), [&](double a, double b) { return std::abs(a - b) <= eps; }), c.end());
            if (closed && !c.empty()) {
                // Seam to the first cut; the rest come after it (those before it, a period later).
                const double first = c.front(), period = dom.Length();
                if (first > dom.Min() + eps && !p.ChangeSurfaceSeam(dir, first)) continue;
                std::vector<double> rest;
                for (size_t i = 1; i < c.size(); ++i) rest.push_back(c[i]);
                c = rest;
                dom = p.Domain(dir);
                for (double& t : c)
                    if (t < dom.Min() + eps) t += period;
                std::sort(c.begin(), c.end());
            }
            double from = dom.Min();
            c.push_back(dom.Max());
            for (double to : c) {
                if (to - from <= eps) continue;
                ON_NurbsSurface piece(p);
                if (piece.Trim(dir, ON_Interval(from, to))) next.push_back(piece);
                from = to;
            }
        }
        pieces = std::move(next);
    }
    if (pieces.size() < 2 && !(lines.size() == 1 && ns.IsClosed(lines[0].dir) && pieces.size() == 1)) return out;
    for (ON_NurbsSurface& p : pieces)
        if (auto b = brepOf(new ON_NurbsSurface(p), f.m_bRev)) out.push_back(std::move(b));
    return out;
}

}  // namespace

std::vector<ON_Interval> isoIntervals(const ON_BrepFace& f, const IsoLine& line)
{
    std::vector<ON_Interval> out;
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return out;
    const ON_Interval across = s->Domain(line.dir), along = s->Domain(1 - line.dir);
    const double eps = 1e-9 * (across.Length() + along.Length());
    if (line.value < across.Min() - eps || line.value > across.Max() + eps) return out;
    // Where the trims cross the line: by their samples, then by bisection on the trim itself.
    // Card 75C: only the loops and trims whose boxes (their curves' control points, round the curves) reach the line
    // are looked at: a face with 1200 holes crossed every hole's trims for every line (a lamp's first box took over 90
    // s). A loop off the line puts no crossing on it, and adds an even count to the inside test at any place on it (the
    // place is outside it, the test's ray meets it twice or not at all): the answers are the same.
    const ON_Brep* b = f.Brep();
    auto reaches = [&](const ON_BoundingBox& bb) {
        const double lo = line.dir == 0 ? bb.m_min.x : bb.m_min.y, hi = line.dir == 0 ? bb.m_max.x : bb.m_max.y;
        return bb.IsValid() ? line.value >= lo - eps && line.value <= hi + eps : true;
    };
    std::vector<std::vector<ON_2dPoint>> loops;
    std::vector<double> hits{along.Min(), along.Max()};
    for (int li = 0; li < f.m_li.Count(); ++li) {
        const ON_BrepLoop& loop = b->m_L[f.m_li[li]];
        ON_BoundingBox loopBox;
        for (int ti = 0; ti < loop.m_ti.Count(); ++ti) loopBox.Union(b->m_T[loop.m_ti[ti]].BoundingBox());
        if (loop.m_ti.Count() > 0 && !reaches(loopBox)) continue;
        if (auto poly = loopPolygon(*b, loop); poly.size() >= 3) loops.push_back(std::move(poly));
        for (int ti = 0; ti < loop.m_ti.Count(); ++ti) {
            const ON_BrepTrim& t = b->m_T[loop.m_ti[ti]];
            if (!reaches(t.BoundingBox())) continue;
            const ON_Interval d = t.Domain();
            const int n = 64 * std::max(1, t.SpanCount());
            auto across_ = [&](double k) {
                const ON_3dPoint p = t.PointAt(k);
                return (line.dir == 0 ? p.x : p.y) - line.value;
            };
            double k0 = d.Min(), a0 = across_(k0);
            for (int i = 1; i <= n; ++i) {
                const double k1 = d.ParameterAt(double(i) / n), a1 = across_(k1);
                if ((a0 < 0) != (a1 < 0) || a1 == 0) {
                    double lo = k0, hi = k1, alo = a0;
                    for (int it = 0; it < 60; ++it) {
                        const double mid = 0.5 * (lo + hi), am = across_(mid);
                        if ((am < 0) == (alo < 0)) lo = mid, alo = am;
                        else hi = mid;
                    }
                    const ON_3dPoint p = t.PointAt(0.5 * (lo + hi));
                    hits.push_back(line.dir == 0 ? p.y : p.x);
                }
                k0 = k1, a0 = a1;
            }
        }
    }
    std::sort(hits.begin(), hits.end());
    // The stretches between neighbouring crossings whose middle lies inside the face.
    for (size_t i = 0; i + 1 < hits.size(); ++i) {
        const double a = std::max(hits[i], along.Min()), z = std::min(hits[i + 1], along.Max());
        if (z - a <= eps) continue;
        if (!insideLoops(loops, uvOn(line, 0.5 * (a + z)))) continue;
        if (!out.empty() && std::abs(out.back().Max() - a) <= eps) out.back().m_t[1] = z;  // continue the last one
        else out.emplace_back(a, z);
    }
    return out;
}

bool insideTrims(const ON_BrepFace& f, double u, double v)
{
    if (f.LoopCount() == 1 && f.OuterLoop() && f.OuterLoop()->TrimCount() > 0) {
        // Quick answer for a face trimmed only by its own surface's edges (W, S, E, N: an x_iso or y_iso trim runs inside
        // a larger surface, as OCCT's faces often do, and is a real trim).
        bool plain = true;
        for (int i = 0; i < f.OuterLoop()->TrimCount() && plain; ++i) {
            const ON_Surface::ISO iso = f.OuterLoop()->Trim(i)->m_iso;
            plain = iso == ON_Surface::W_iso || iso == ON_Surface::S_iso || iso == ON_Surface::E_iso || iso == ON_Surface::N_iso;
        }
        if (plain) return true;
    }
    // A place on the surface's own edge is asked about just inside it (the edge itself is the trim).
    const ON_Interval du = f.SurfaceOf()->Domain(0), dv = f.SurfaceOf()->Domain(1);
    const double eu = 1e-6 * du.Length(), ev = 1e-6 * dv.Length();
    u = std::clamp(u, du.Min() + eu, du.Max() - eu);
    v = std::clamp(v, dv.Min() + ev, dv.Max() - ev);
    for (const ON_Interval& in : isoIntervals(f, IsoLine{0, u}))
        if (in.Includes(v) || std::abs(v - in.Min()) <= ev || std::abs(v - in.Max()) <= ev) return true;
    return false;
}

std::vector<std::unique_ptr<ON_Curve>> isoCurves(const ON_BrepFace& f, const IsoLine& line)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return out;
    for (const ON_Interval& iv : isoIntervals(f, line)) {
        // IsoCurve(dir, c): dir 0 lets the first parameter run with the second fixed, so a line at
        // u = value (it runs along v) is IsoCurve(1, value).
        std::unique_ptr<ON_Curve> c(s->IsoCurve(1 - line.dir, line.value));
        if (c && c->Trim(iv)) out.push_back(std::move(c));
    }
    return out;
}

IsoSplit splitAtIsoLines(const ON_Brep& b, int face, const std::vector<IsoLine>& lines, double tol)
{
    IsoSplit out;
    if (face < 0 || face >= b.m_F.Count() || lines.empty()) {
        out.why = "Nothing to split.";
        return out;
    }
    const ON_BrepFace& f = b.m_F[face];
    if (b.m_F.Count() == 1 && b.FaceIsSurface(0)) {
        out.pieces = splitUntrimmed(f, lines);
        if (out.pieces.empty()) out.why = "Those lines do not cut the surface.";
        return out;
    }
    // Trimmed, or a face of a polysurface: cut along the stretches inside the face.
    const ON_Surface* s = f.SurfaceOf();
    std::vector<FaceCut> cuts;
    for (const IsoLine& l : lines)
        for (const ON_Interval& iv : isoIntervals(f, l)) {
            std::unique_ptr<ON_Curve> c(s->IsoCurve(1 - l.dir, l.value));
            if (!c || !c->Trim(iv)) continue;
            FaceCut fc;
            fc.faceA = face;
            fc.curve = std::move(c);
            fc.uvA = std::make_unique<ON_LineCurve>(uvOn(l, iv.Min()), uvOn(l, iv.Max()));
            cuts.push_back(std::move(fc));
        }
    if (cuts.empty()) {
        out.why = "Those lines do not cut the surface.";
        return out;
    }
    BrepPieces bp = splitAlong(b, cuts, tol);
    if (!bp.whole) {
        out.why = bp.warning.empty() ? "The surface could not be cut there." : bp.warning;
        return out;
    }
    if (b.m_F.Count() > 1) {
        if (bp.whole->m_F.Count() > b.m_F.Count()) out.whole = std::move(bp.whole);
        else out.why = "Those lines do not cut the face.";
        return out;
    }
    if (bp.regions < 2) {
        out.why = "Those lines do not cut the surface.";
        return out;
    }
    for (int r = 0; r < bp.regions; ++r)
        if (auto p = regionBrep(bp, r)) out.pieces.push_back(std::move(p));
    return out;
}

}  // namespace dn
