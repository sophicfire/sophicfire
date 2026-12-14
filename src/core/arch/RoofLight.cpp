// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C5: roof lanterns, raised crowns and clerestory bands (RoofLight.h).
#include "core/arch/RoofLight.h"

#include <algorithm>
#include <cmath>

#include "core/Boolean.h"
#include "core/MoreIntersect.h"
#include "core/UrbanPlan.h"

namespace dn::arch::rooflight {

namespace bld = dn::arch::building;

namespace {

constexpr double kDeg = ON_PI / 180.0;

double len(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }

std::unique_ptr<ON_Brep> fresh() { return std::unique_ptr<ON_Brep>(ON_Brep::New()); }

void keep(std::vector<std::unique_ptr<ON_Brep>>& to, std::unique_ptr<ON_Brep> b)
{
    if (b && b->m_F.Count() > 0) to.push_back(std::move(b));
}

// A profile standing in the vertical plane through the line a->b (moved `off` to its left), between a lower and an
// upper line sampled at s (along it from a), pushed `thick` further left. The lines' samples must not cross.
void upright(ON_Brep& b, const Pt& a, const Pt& bb, double off, const std::vector<double>& s, const std::vector<double>& lo, const std::vector<double>& hi,
             double thick)
{
    const ON_2dVector d = bb - a;
    const double L = len(d);
    if (!(L > 0) || s.size() < 2) return;
    const ON_2dVector x = d / L, left(-x.y, x.x);
    const Pt o = a + left * off;
    ON_Plane pl(ON_3dPoint(o.x, o.y, 0), ON_3dVector(x.x, x.y, 0), ON_3dVector::ZAxis);
    Ring prof;
    for (size_t i = 0; i < s.size(); ++i) prof.push_back(Pt(s[i], lo[i]));
    for (size_t i = s.size(); i-- > 0;) prof.push_back(Pt(s[i], hi[i]));
    // collinear and repeated points out (a band on a level roof is four corners)
    Ring q;
    const size_t n = prof.size();
    for (size_t i = 0; i < n; ++i) {
        const Pt& p0 = prof[(i + n - 1) % n];
        const Pt& p1 = prof[i];
        const Pt& p2 = prof[(i + 1) % n];
        const ON_2dVector u = p1 - p0, v = p2 - p1;
        if (len(v) < 1e-9 * (1 + std::fabs(p1.x) + std::fabs(p1.y))) continue;
        if (std::fabs(u.x * v.y - u.y * v.x) <= 1e-9 * (len(u) * len(v) + 1e-300) && u * v > 0) continue;
        q.push_back(p1);
    }
    if (q.size() < 3 || std::fabs(dn::urban::signedArea(q)) < 1e-12 * L * L) return;
    bld::appendPrism(b, pl, q, {}, ON_3dVector(left.x, left.y, 0) * thick);
}

// Samples along [s0, s1] about `step` apart (both ends in).
std::vector<double> samples(double s0, double s1, double step)
{
    std::vector<double> s;
    const int k = std::max(1, int(std::ceil((s1 - s0) / std::max(step, 1e-9) - 1e-9)));
    for (int i = 0; i <= k; ++i) s.push_back(s0 + (s1 - s0) * i / k);
    return s;
}

// Level blades between a lower and an upper line (sampled at s), `pitch` apart: each blade a box where both lines leave
// room for it.
void blades(ON_Brep& b, const Pt& a, const Pt& bb, double off, const std::vector<double>& s, const std::vector<double>& lo, const std::vector<double>& hi,
            double depth, double m)
{
    const ON_2dVector d = bb - a;
    const double L = len(d);
    if (!(L > 0) || s.size() < 2) return;
    const ON_2dVector x = d / L, left(-x.y, x.x);
    const double zlo = *std::min_element(lo.begin(), lo.end()), zhi = *std::max_element(hi.begin(), hi.end());
    const double pitch = 0.2 * m, t = 0.04 * m;
    for (double z = zlo + 0.5 * pitch; z + t < zhi; z += pitch) {
        // runs of samples where the blade fits
        double r0 = -1, r1 = -1;
        auto flush = [&] {
            if (r0 >= 0 && r1 - r0 > 0.1 * m) {
                const Pt p = a + x * r0 + left * off;
                bld::appendBox(b, ON_3dPoint(p.x, p.y, z), ON_3dVector(x.x, x.y, 0) * (r1 - r0), ON_3dVector(left.x, left.y, 0) * depth, ON_3dVector(0, 0, t));
            }
            r0 = r1 = -1;
        };
        for (size_t i = 0; i < s.size(); ++i) {
            const bool fits = lo[i] <= z - 0.02 * m && hi[i] >= z + t + 0.02 * m;
            if (fits) {
                if (r0 < 0) r0 = s[i];
                r1 = s[i];
            } else {
                flush();
            }
        }
        flush();
    }
}

// Upright bars (mullions) at s between the lines.
void bars(ON_Brep& b, const Pt& a, const Pt& bb, double off, const std::vector<double>& at, const std::function<double(double)>& lo,
          const std::function<double(double)>& hi, double width, double depth)
{
    const ON_2dVector d = bb - a;
    const double L = len(d);
    if (!(L > 0)) return;
    const ON_2dVector x = d / L, left(-x.y, x.x);
    for (double s : at) {
        const double z0 = lo(s), z1 = hi(s);
        if (!(z1 - z0 > 0.05 * width)) continue;
        const Pt p = a + x * (s - 0.5 * width) + left * off;
        bld::appendBox(b, ON_3dPoint(p.x, p.y, z0), ON_3dVector(x.x, x.y, 0) * width, ON_3dVector(left.x, left.y, 0) * depth, ON_3dVector(0, 0, z1 - z0));
    }
}

double sampleAt(const std::vector<double>& s, const std::vector<double>& v, double x)
{
    if (s.empty()) return 0;
    if (x <= s.front()) return v.front();
    for (size_t i = 1; i < s.size(); ++i)
        if (x <= s[i]) {
            const double t = (x - s[i - 1]) / std::max(s[i] - s[i - 1], 1e-300);
            return v[i - 1] + t * (v[i] - v[i - 1]);
        }
    return v.back();
}

// Glazed area of a band of glass between the lines over [s0, s1] (one side).
double areaBetween(const std::vector<double>& s, const std::vector<double>& lo, const std::vector<double>& hi)
{
    double a = 0;
    for (size_t i = 1; i < s.size(); ++i) a += (s[i] - s[i - 1]) * 0.5 * (std::max(0.0, hi[i] - lo[i]) + std::max(0.0, hi[i - 1] - lo[i - 1]));
    return a;
}

std::unique_ptr<ON_Brep> joined(std::vector<std::unique_ptr<ON_Brep>>& v)
{
    if (v.empty()) return nullptr;
    auto out = std::move(v.front());
    for (size_t i = 1; i < v.size(); ++i)
        if (v[i]) out->Append(*v[i]);
    return out;
}

std::unique_ptr<ON_Brep> prismOf(const Ring& outline, double z0, double z1)
{
    auto p = fresh();
    ON_Plane pl = ON_Plane::World_xy;
    pl.origin = ON_3dPoint(0, 0, z0);
    pl.UpdateEquation();
    bld::appendPrism(*p, pl, outline, {}, ON_3dVector(0, 0, z1 - z0));
    return p;
}

}  // namespace

// ---- the roof's top

Surface::Surface(const std::vector<const ON_Brep*>& roofs, double tol)
{
    bool any = false;
    for (const ON_Brep* b : roofs) {
        if (!b) continue;
        const auto mesh = meshOfBrep(*b, std::max(tol, 1e-9));
        if (!mesh) continue;
        const int nv = mesh->VertexCount();
        for (int f = 0; f < mesh->FaceCount(); ++f) {
            const ON_MeshFace& mf = mesh->m_F[f];
            const int k = mf.IsQuad() ? 2 : 1;
            for (int t = 0; t < k; ++t) {
                const int i0 = mf.vi[0], i1 = t == 0 ? mf.vi[1] : mf.vi[2], i2 = t == 0 ? mf.vi[2] : mf.vi[3];
                if (i0 < 0 || i1 < 0 || i2 < 0 || i0 >= nv || i1 >= nv || i2 >= nv) continue;
                Tri tr;
                tr.a = ON_3dPoint(mesh->m_V[i0]), tr.b = ON_3dPoint(mesh->m_V[i1]), tr.c = ON_3dPoint(mesh->m_V[i2]);
                tr.x0 = std::min({tr.a.x, tr.b.x, tr.c.x}), tr.x1 = std::max({tr.a.x, tr.b.x, tr.c.x});
                tr.y0 = std::min({tr.a.y, tr.b.y, tr.c.y}), tr.y1 = std::max({tr.a.y, tr.b.y, tr.c.y});
                // upright triangles have no area seen from above: they are the walls' faces, not the top
                const double area2 = (tr.b.x - tr.a.x) * (tr.c.y - tr.a.y) - (tr.b.y - tr.a.y) * (tr.c.x - tr.a.x);
                if (std::fabs(area2) < 1e-14 * (1 + (tr.x1 - tr.x0) * (tr.y1 - tr.y0))) continue;
                const double z0 = std::min({tr.a.z, tr.b.z, tr.c.z}), z1 = std::max({tr.a.z, tr.b.z, tr.c.z});
                zmin_ = any ? std::min(zmin_, z0) : z0, zmax_ = any ? std::max(zmax_, z1) : z1;
                any = true;
                tris_.push_back(tr);
            }
        }
    }
}

bool Surface::topAt(double x, double y, double& z) const
{
    bool hit = false;
    for (const Tri& t : tris_) {
        if (x < t.x0 || x > t.x1 || y < t.y0 || y > t.y1) continue;
        const double d = (t.b.y - t.c.y) * (t.a.x - t.c.x) + (t.c.x - t.b.x) * (t.a.y - t.c.y);
        if (std::fabs(d) < 1e-300) continue;
        const double l1 = ((t.b.y - t.c.y) * (x - t.c.x) + (t.c.x - t.b.x) * (y - t.c.y)) / d;
        const double l2 = ((t.c.y - t.a.y) * (x - t.c.x) + (t.a.x - t.c.x) * (y - t.c.y)) / d;
        const double l3 = 1 - l1 - l2;
        const double e = -1e-9;
        if (l1 < e || l2 < e || l3 < e) continue;
        const double zz = l1 * t.a.z + l2 * t.b.z + l3 * t.c.z;
        if (!hit || zz > z) z = zz;
        hit = true;
    }
    return hit;
}

double Surface::topNear(const Pt& p, const Pt& toward, double fallback) const
{
    double z = 0;
    for (int k = 0; k <= 20; ++k) {
        const Pt q = p + (toward - p) * (k / 20.0);
        if (topAt(q.x, q.y, z)) return z;
    }
    return fallback;
}

Ring Rect::ring() const
{
    const ON_2dVector w = v();
    return {c - u * hu - w * hv, c + u * hu - w * hv, c + u * hu + w * hv, c - u * hu + w * hv};
}

// ---- the box lantern

bool boxLantern(const Surface& roof, const Lantern& l, Made& out, std::string& why)
{
    const double m = l.m;
    if (roof.empty()) return why = "no roof under the lantern", false;
    const Ring R = l.at.ring();
    const Pt c = l.at.c;
    // the glazed edges
    std::vector<char> glazed(4, 0);
    int high = -1;  // the edge a shed top rises to
    {
        double best = -1e300;
        for (int k = 0; k < 4; ++k) {
            const ON_2dVector d = R[size_t((k + 1) % 4)] - R[size_t(k)];
            const ON_2dVector n = ON_2dVector(d.y, -d.x) / std::max(len(d), 1e-300);
            const double f = n * l.toward;
            if (f > best) best = f, high = k;
        }
        const bool longU = l.at.hu >= l.at.hv;  // edges 0 and 2 run along u
        for (int k = 0; k < 4; ++k) {
            if (l.glazing == "all" || l.glazing == "vent") glazed[size_t(k)] = 1;
            else if (l.glazing == "two_sides") glazed[size_t(k)] = (k % 2 == 0) == longU;
            else if (l.glazing == "one_side") glazed[size_t(k)] = k == high;
        }
    }
    const bool shed = l.cap == "shed" && high >= 0;
    const Pt ha = R[size_t(high)], hb = R[size_t((high + 1) % 4)];
    const ON_2dVector hx = (hb - ha) / std::max(len(hb - ha), 1e-300), hin(-hx.y, hx.x);
    const double depthAcross = std::fabs((R[size_t((high + 2) % 4)] - ha) * hin);
    const double tanS = std::tan(std::clamp(l.slope, 0.0, 40.0) * kDeg);
    auto topAt = [&](const Pt& p) { return shed ? l.top - tanS * std::max(0.0, (p - ha) * hin) : l.top; };
    // every edge: the roof under it, the top over it
    struct EdgeS {
        Pt a, b;
        double L = 0;
        std::vector<double> s, roof, top;
    };
    std::vector<EdgeS> es(4);
    double lowest = 1e300;
    for (int k = 0; k < 4; ++k) {
        EdgeS& e = es[size_t(k)];
        e.a = R[size_t(k)], e.b = R[size_t((k + 1) % 4)];
        e.L = len(e.b - e.a);
        e.s = samples(0, e.L, 0.25 * m);
        const ON_2dVector x = (e.b - e.a) / std::max(e.L, 1e-300);
        for (double s : e.s) {
            const Pt p = e.a + x * s;
            e.roof.push_back(roof.topNear(p, c, roof.maxZ()));
            e.top.push_back(topAt(p));
            lowest = std::min(lowest, e.top.back() - e.roof.back());
        }
    }
    if (lowest < l.upstand + l.head + 0.25 * m) return why = "the lantern would not rise clear of the roof under it (raise its rise)", false;
    auto walls = fresh(), glass = fresh(), frames = fresh();
    const double sink = 0.15 * m, post = std::min(l.wall + 0.1 * m, 0.25 * std::min(l.at.hu, l.at.hv) * 2);
    for (int k = 0; k < 4; ++k) {
        const EdgeS& e = es[size_t(k)];
        std::vector<double> foot, sill, head, top;
        for (size_t i = 0; i < e.s.size(); ++i) {
            foot.push_back(e.roof[i] - sink);
            top.push_back(e.top[i]);
            head.push_back(e.top[i] - l.head);
            sill.push_back(std::min(e.roof[i] + l.upstand, e.top[i] - l.head - 0.25 * m));
        }
        if (!glazed[size_t(k)] || e.L < 2 * post + 0.4 * m) {
            upright(*walls, e.a, e.b, 0, e.s, foot, top, l.wall);
            continue;
        }
        // the corners solid, the upstand under the glass, the head over it
        auto part = [&](double s0, double s1, const std::vector<double>& lo, const std::vector<double>& hi, ON_Brep& into, double off, double thick) {
            std::vector<double> s = samples(s0, s1, 0.25 * m), a, b;
            for (double x : s) a.push_back(sampleAt(e.s, lo, x)), b.push_back(sampleAt(e.s, hi, x));
            upright(into, e.a, e.b, off, s, a, b, thick);
            return std::make_tuple(s, a, b);
        };
        part(0, post, foot, top, *walls, 0, l.wall);
        part(e.L - post, e.L, foot, top, *walls, 0, l.wall);
        part(post, e.L - post, foot, sill, *walls, 0, l.wall);
        part(post, e.L - post, head, top, *walls, 0, l.wall);
        std::vector<double> s = samples(post, e.L - post, 0.1 * m), lo, hi;
        for (double x : s) lo.push_back(sampleAt(e.s, sill, x)), hi.push_back(sampleAt(e.s, head, x));
        const double gt = 0.04 * m, goff = 0.5 * (l.wall - gt);
        if (l.glazing == "vent" || l.face == "louvre") {
            blades(*frames, e.a, e.b, 0.1 * l.wall, s, lo, hi, 0.8 * l.wall, m);
        } else {
            upright(*glass, e.a, e.b, goff, s, lo, hi, gt);
            out.glassArea += areaBetween(s, lo, hi);
            // mullions
            const int nb = std::max(0, int(std::ceil((e.L - 2 * post) / std::max(l.mullions, 0.3 * m) - 1e-9)) - 1);
            std::vector<double> at;
            for (int i = 1; i <= nb; ++i) at.push_back(post + (e.L - 2 * post) * i / (nb + 1));
            bars(*frames, e.a, e.b, 0.15 * l.wall, at, [&](double x) { return sampleAt(s, lo, x); }, [&](double x) { return sampleAt(s, hi, x); }, 0.06 * m,
                 0.7 * l.wall);
        }
    }
    keep(out.walls, std::move(walls));
    keep(out.glass, std::move(glass));
    keep(out.frames, std::move(frames));
    // the cap: a flat slab, or a shed plate falling away from the glazed side
    auto cap = fresh();
    if (!shed) {
        Rect r = l.at;
        r.hu += l.capOver, r.hv += l.capOver;
        ON_Plane pl = ON_Plane::World_xy;
        pl.origin = ON_3dPoint(0, 0, l.top);
        pl.UpdateEquation();
        bld::appendPrism(*cap, pl, r.ring(), {}, ON_3dVector(0, 0, l.capThick));
    } else {
        const double Lh = len(hb - ha);
        const ON_3dVector X(hx.x, hx.y, 0);
        ON_3dVector Y(hin.x, hin.y, -tanS);
        Y.Unitize();
        const Pt o2 = ha - hx * l.capOver - hin * l.capOver;
        const double zo = l.top + tanS * l.capOver;
        ON_Plane pl(ON_3dPoint(o2.x, o2.y, zo), X, Y);
        const double run = (depthAcross + 2 * l.capOver) / std::cos(std::atan(tanS));
        Ring r{Pt(0, 0), Pt(Lh + 2 * l.capOver, 0), Pt(Lh + 2 * l.capOver, run), Pt(0, run)};
        ON_3dVector up = pl.zaxis;
        if (up.z < 0) up = -up;
        bld::appendPrism(*cap, pl, r, {}, up * l.capThick);
        if (l.face == "pv") {
            auto pv = fresh();
            ON_Plane pp = pl;
            pp.origin = pl.origin + up * l.capThick;
            pp.UpdateEquation();
            const double in = 0.2 * m;
            Ring q{Pt(in, in), Pt(Lh + 2 * l.capOver - in, in), Pt(Lh + 2 * l.capOver - in, run - in), Pt(in, run - in)};
            bld::appendPrism(*pv, pp, q, {}, up * (0.05 * m));
            keep(out.panels, std::move(pv));
        }
    }
    keep(out.roofs, std::move(cap));
    return true;
}

std::unique_ptr<ON_Brep> cutWell(const ON_Brep& b, const Ring& outline, double z0, double z1, double tol, std::string& why)
{
    ON_BoundingBox bb = b.BoundingBox();
    ON_BoundingBox ob;
    for (const Pt& p : outline) ob.Set(ON_3dPoint(p.x, p.y, z0), true), ob.Set(ON_3dPoint(p.x, p.y, z1), true);
    if (!bb.IsValid() || !ob.IsValid() || !bb.Intersection(ob)) return nullptr;
    const auto cutter = prismOf(outline, z0, z1);
    BooleanResult r = booleanSolids(b, *cutter, BooleanOp::Difference, tol);
    if (!r.error.empty() && r.breps.empty()) {
        why = r.error;
        return nullptr;
    }
    if (!r.meet) return nullptr;
    return joined(r.breps);
}

// ---- the raised crown

bool raisedCrown(const ON_Brep& roof, const Surface& surface, const Crown& c, double tol, Made& out, std::unique_ptr<ON_Brep>& cutRoof, std::string& why)
{
    const double m = c.m;
    const Ring R = c.at.ring();
    const double z0 = surface.minZ() - 1 * m, z1 = surface.maxZ() + 1 * m;
    const auto box = prismOf(R, z0, z1);
    BooleanResult in = booleanSolids(roof, *box, BooleanOp::Intersection, tol);
    if (in.breps.empty()) return why = "the roof is not under the crown" + (in.error.empty() ? std::string() : " (" + in.error + ")"), false;
    ON_Brep down(roof);
    down.Translate(ON_3dVector(0, 0, -c.thick));
    std::vector<const ON_Brep*> first, second{&down};
    for (const auto& b : in.breps) first.push_back(b.get());
    BooleanResult skin = booleanSets(first, second, BooleanOp::Difference, tol);
    if (skin.breps.empty()) return why = "the roof's top skin under the crown was not cut out" + (skin.error.empty() ? std::string() : " (" + skin.error + ")"), false;
    std::string w2;
    auto rest = cutWell(roof, R, z0, z1, tol, w2);
    if (!rest) return why = "the light well was not cut through the roof" + (w2.empty() ? std::string() : " (" + w2 + ")"), false;
    auto crown = joined(skin.breps);
    crown->Translate(ON_3dVector(0, 0, c.rise + c.thick));
    keep(out.roofs, std::move(crown));
    cutRoof = std::move(rest);
    // the slot round it: glass, louvres or open, on posts at the corners
    auto glass = fresh(), frames = fresh();
    for (int k = 0; k < 4; ++k) {
        const Pt a = R[size_t(k)], b = R[size_t((k + 1) % 4)];
        const double L = len(b - a);
        const ON_2dVector x = (b - a) / std::max(L, 1e-300);
        std::vector<double> s = samples(0, L, 0.1 * m), lo, hi;
        for (double t : s) {
            const double f = surface.topNear(a + x * t, c.at.c, surface.maxZ());
            lo.push_back(f), hi.push_back(f + c.rise);
        }
        if (c.glazing == "vent") {
            blades(*frames, a, b, 0.02 * m, s, lo, hi, 0.12 * m, m);
        } else if (c.glazing != "open") {
            upright(*glass, a, b, 0.02 * m, s, lo, hi, 0.04 * m);
            out.glassArea += areaBetween(s, lo, hi);
        }
        const double pw = 0.08 * m;
        bars(*frames, a, b, 0, {0.5 * pw, L - 0.5 * pw}, [&](double t) { return sampleAt(s, lo, t); }, [&](double t) { return sampleAt(s, hi, t); }, pw, pw);
    }
    keep(out.glass, std::move(glass));
    keep(out.frames, std::move(frames));
    return true;
}

// ---- a clerestory band

void band(const Band& sp, Made& out)
{
    const double m = sp.m;
    const double L = len(sp.b - sp.a);
    if (!(L > 0.2 * m)) return;
    const double share = std::clamp(sp.share, 0.05, 1.0);
    const double s0 = 0.5 * (1 - share) * L, s1 = L - s0;
    auto topOf = [&](double s) { return sp.topA + (sp.topB - sp.topA) * s / L; };
    auto walls = fresh(), glass = fresh(), frames = fresh();
    auto solid = [&](double a, double b) {
        if (b - a < 0.01 * m) return;
        std::vector<double> s = samples(a, b, L), lo, hi;
        for (double x : s) lo.push_back(sp.z0), hi.push_back(topOf(x));
        upright(*walls, sp.a, sp.b, 0, s, lo, hi, sp.wall);
    };
    solid(0, s0);
    solid(s1, L);
    std::vector<double> s = samples(s0, s1, L), lo, hi;
    for (double x : s) lo.push_back(sp.z0), hi.push_back(topOf(x));
    if (sp.louvre) {
        blades(*frames, sp.a, sp.b, sp.inset, s, lo, hi, std::max(0.1 * m, sp.wall * 0.6), m);
    } else {
        upright(*glass, sp.a, sp.b, sp.inset, s, lo, hi, sp.thick);
        out.glassArea += areaBetween(s, lo, hi);
    }
    // mullions, the ends included when the band runs the whole line (they carry what is over it)
    const int nb = std::max(1, int(std::ceil((s1 - s0) / std::max(sp.mullions, 0.3 * m) - 1e-9)));
    std::vector<double> at;
    const double w = 0.08 * m;
    for (int i = 0; i <= nb; ++i) {
        const double x = s0 + (s1 - s0) * i / nb;
        if ((i == 0 && s0 > 0.01 * m) || (i == nb && s1 < L - 0.01 * m)) continue;
        at.push_back(std::clamp(x, s0 + 0.5 * w, s1 - 0.5 * w));
    }
    bars(*frames, sp.a, sp.b, std::max(0.0, sp.inset - 0.03 * m), at, [&](double) { return sp.z0; }, topOf, w, std::max(0.1 * m, sp.thick + 0.06 * m));
    out.bandLength += s1 - s0;
    keep(out.walls, std::move(walls));
    keep(out.glass, std::move(glass));
    keep(out.frames, std::move(frames));
}

}  // namespace dn::arch::rooflight
