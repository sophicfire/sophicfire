// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SurfaceQuality.h"

#include <algorithm>
#include <cmath>

#include "core/Continuity.h"
#include "core/CurveMath.h"

namespace dn {

namespace {

constexpr double kDeg = 180.0 / ON_PI;

ON_3dVector unitOf(ON_3dVector v)
{
    return v.Unitize() ? v : ON_3dVector::ZeroVector;
}

double angleDeg(const ON_3dVector& a, const ON_3dVector& b)
{
    const double la = a.Length(), lb = b.Length();
    if (la <= 0 || lb <= 0) return 0;
    return std::acos(std::clamp(ON_DotProduct(a, b) / (la * lb), -1.0, 1.0)) * kDeg;
}

// -1 when the brep is a solid whose faces point in (its outward normals are the faces' turned over).
int solidFlip(const ON_Brep& b) { return b.IsSolid() && b.SolidOrientation() == -1 ? -1 : 1; }

// ---- A face's trimmed part: its loops as polygons in (u, v) ----------------------------------------------------

struct FaceDomain {
    std::vector<std::vector<ON_2dPoint>> loops;
    ON_Interval u, v;  // the loops' extent (the surface's domain when untrimmed)
    bool trimmed = false;

    bool inside(double x, double y) const
    {
        if (!trimmed) return true;
        bool in = false;
        for (const auto& poly : loops)
            for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
                if (((poly[i].y > y) != (poly[j].y > y)) &&
                    x < (poly[j].x - poly[i].x) * (y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
                    in = !in;
        return in;
    }
};

FaceDomain domainOf(const ON_Brep& b, int fi)
{
    FaceDomain d;
    const ON_BrepFace& f = b.m_F[fi];
    const ON_Surface* s = f.SurfaceOf();
    if (s) d.u = s->Domain(0), d.v = s->Domain(1);
    d.trimmed = !b.FaceIsSurface(fi);
    if (!d.trimmed) return d;
    double lo[2] = {ON_DBL_MAX, ON_DBL_MAX}, hi[2] = {-ON_DBL_MAX, -ON_DBL_MAX};
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* l = f.Loop(li);
        if (!l) continue;
        std::vector<ON_2dPoint> poly;
        for (int ti = 0; ti < l->TrimCount(); ++ti) {
            const ON_BrepTrim* t = l->Trim(ti);
            if (!t) continue;
            const ON_Interval td = t->Domain();
            const int n = t->IsLinear() ? 1 : 24;
            for (int k = 0; k < n; ++k) {
                const ON_3dPoint p = t->PointAt(td.ParameterAt(double(k) / n));
                poly.emplace_back(p.x, p.y);
                for (int c = 0; c < 2; ++c) lo[c] = std::min(lo[c], p[c]), hi[c] = std::max(hi[c], p[c]);
            }
        }
        if (poly.size() >= 3) d.loops.push_back(std::move(poly));
    }
    if (d.loops.empty()) d.trimmed = false;
    else if (hi[0] > lo[0] && hi[1] > lo[1]) d.u.Set(lo[0], hi[0]), d.v.Set(lo[1], hi[1]);
    return d;
}

// The surface's derivatives at (u, v) and its unit normal there; false at a pole.
struct SurfacePoint {
    ON_3dPoint p;
    ON_3dVector su, sv, suu, suv, svv, n;
};
bool evalAt(const ON_Surface& s, double u, double v, SurfacePoint& out)
{
    if (!s.Ev2Der(u, v, out.p, out.su, out.sv, out.suu, out.suv, out.svv)) return false;
    ON_3dVector n = ON_CrossProduct(out.su, out.sv);
    const double scale = out.su.Length() * out.sv.Length();
    if (scale <= 0 || n.Length() <= 1e-10 * scale) return false;
    out.n = unitOf(n);
    return true;
}

// Principal curvatures with convex positive: bulging towards the outward normal (`sign` turns the surface's normal
// into the outward one).
bool principal(const SurfacePoint& sp, int sign, double& k1, double& k2)
{
    double gauss = 0, mean = 0, a = 0, c = 0;
    ON_3dVector K1, K2;
    if (!ON_EvPrincipalCurvatures(sp.su, sp.sv, sp.suu, sp.suv, sp.svv, sp.n, &gauss, &mean, &a, &c, K1, K2)) return false;
    if (!std::isfinite(a) || !std::isfinite(c)) return false;
    k1 = -sign * a, k2 = -sign * c;  // openNURBS: towards the normal is positive; a sphere's is negative seen from outside
    return true;
}

double faceSize(const ON_Brep& b, int fi)
{
    ON_BoundingBox box = b.m_F[fi].BoundingBox();
    const double d = box.IsValid() ? box.Diagonal().Length() : 0;
    return d > 0 ? d : 1;
}

// One section's curvature comb: inflections (the sign changing between values clear of the noise), its total variation
// (sum of the changes) times its length.
struct SectionScan {
    int inflections = 0;
    double variation = 0, length = 0;
    std::vector<ON_3dPoint> at;
};
SectionScan scan(const std::vector<double>& k, const std::vector<ON_3dPoint>& p)
{
    SectionScan r;
    if (k.size() < 3) return r;
    for (size_t i = 1; i < p.size(); ++i) r.length += p[i].DistanceTo(p[i - 1]);
    if (r.length <= 0) return r;
    double most = 0;
    for (double x : k) most = std::max(most, std::abs(x));
    const double flat = 1e-3 / r.length;  // a radius a thousand times the section's length: straight
    if (most <= flat) return r;
    const double eps = std::max(0.02 * most, flat);
    int last = 0;
    size_t lastAt = 0;
    double tv = 0;
    for (size_t i = 0; i < k.size(); ++i) {
        if (i) tv += std::abs(k[i] - k[i - 1]);
        if (std::abs(k[i]) <= eps) continue;
        const int s = k[i] > 0 ? 1 : -1;
        if (last && s != last) {
            ++r.inflections;
            // Where the comb crosses: between the last value on the other side and this one, nearest zero.
            size_t z = lastAt;
            for (size_t j = lastAt; j <= i; ++j)
                if (std::abs(k[j]) < std::abs(k[z])) z = j;
            r.at.push_back(p[z]);
        }
        last = s, lastAt = i;
    }
    r.variation = tv * r.length;
    return r;
}

void addScan(Fairness& f, const SectionScan& s, const ON_3dPoint& middle)
{
    ++f.sections;
    f.inflections += s.inflections;
    if (s.inflections) ++f.sectionsWithInflections;
    if (s.inflections > f.mostInflections) f.mostInflections = s.inflections, f.mostAt = s.at.empty() ? middle : s.at.front();
    for (const auto& p : s.at)
        if (f.inflectionAt.size() < 10) f.inflectionAt.push_back(p);
    f.variation += s.variation;  // a sum here; made a mean at the end
    if (s.variation > f.worstVariation) f.worstVariation = s.variation, f.worstAt = middle;
}

SeamQuality fromComparison(const EdgeComparison& c, const QualityLimits& lim)
{
    SeamQuality q;
    q.length = c.length;
    q.samples = int(c.samples.size());
    if (!c.ok || c.samples.empty()) {
        q.level = "not measured";
        return q;
    }
    q.measured = true;
    const double kflat = lim.size > 0 ? 1e-4 / lim.size : 0;
    double worstCurv = -1;
    for (const EdgeSample& e : c.samples) {
        if (e.distance > q.gap || !q.gapAt.IsValid()) q.gap = e.distance, q.gapAt = e.a;
        const double ang = e.angle * kDeg;
        if (ang > q.angle || !q.angleAt.IsValid()) q.angle = ang, q.angleAt = e.a;
        const double la = e.curvatureA.Length(), lb = e.curvatureB.Length();
        const double diff = (e.curvatureA - e.curvatureB).Length();
        const double big = std::max(la, lb);
        double rel = big > kflat && big > 0 ? diff / big : 0;
        if (diff <= kflat) rel = 0;
        if (rel > worstCurv) {
            worstCurv = rel;
            q.curvature = rel, q.curvatureAbs = diff, q.curvatureAt = e.a;
            q.radiusA = la > kflat ? 1 / la : 0, q.radiusB = lb > kflat ? 1 / lb : 0;
        }
        // The reflected view rays (r = v - 2 (v.n) n, the same whichever way n points) and how fast they turn going
        // across the seam from b into a: dn/ds = -k D along the direction D (k the normal curvature).
        const ON_3dVector nA = unitOf(e.normalA), nB = unitOf(e.normalB);
        if (nA.IsZero() || nB.IsZero()) continue;
        const ON_3dVector v = lim.view ? unitOf(*lim.view) : -nA;
        const ON_3dVector rA = v - 2 * (v * nA) * nA, rB = v - 2 * (v * nB) * nB;
        const double jump = angleDeg(rA, rB);
        const ON_3dVector dnA = -(e.curvatureA * nA) * unitOf(e.inwardA);
        const ON_3dVector dnB = (e.curvatureB * nB) * unitOf(e.inwardB);
        const ON_3dVector drA = -2 * ((v * dnA) * nA + (v * nA) * dnA);
        const ON_3dVector drB = -2 * ((v * dnB) * nB + (v * nB) * dnB);
        double turn = (drA - drB).Length() * kDeg;
        if (diff <= kflat) turn = 0;
        if (jump > q.reflectionJump || turn > q.reflectionTurn || !q.reflectionAt.IsValid()) q.reflectionAt = e.a;
        q.reflectionJump = std::max(q.reflectionJump, jump);
        q.reflectionTurn = std::max(q.reflectionTurn, turn);
    }
    if (q.gap > lim.distance) q.level = "gap";
    else if (q.angle > lim.angleDegrees) q.level = "G0";
    else if (q.curvature > lim.curvature) q.level = "G1";
    else q.level = "G2";
    return q;
}

ContinuityLimits continuityLimits(const QualityLimits& lim)
{
    ContinuityLimits c;
    c.distance = lim.distance;
    c.angle = lim.angleDegrees / kDeg;
    c.curvature = lim.curvature;
    return c;
}

}  // namespace

bool levelAtLeast(const std::string& level, const std::string& wanted)
{
    auto rank = [](const std::string& s) {
        if (s == "G2" || s == "g2") return 2;
        if (s == "G1" || s == "g1") return 1;
        if (s == "G0" || s == "g0") return 0;
        return -1;
    };
    return rank(level) >= rank(wanted);
}

SeamQuality edgeQuality(const ON_Brep& b, int edge, const QualityLimits& lim, int samples)
{
    SeamQuality q;
    q.edge = edge;
    if (edge < 0 || edge >= b.m_E.Count()) {
        q.level = "not measured";
        return q;
    }
    const ON_BrepEdge& e = b.m_E[edge];
    auto faceOf = [&](int ti) { return b.m_T[ti].m_li >= 0 ? b.m_L[b.m_T[ti].m_li].m_fi : -1; };
    if (e.m_ti.Count() > 0) q.faceA = faceOf(e.m_ti[0]);
    if (e.m_ti.Count() < 2) {
        q.open = true;
        q.level = "open";
        q.length = arcLength(e, e.Domain()[0], e.Domain()[1]);
        return q;
    }
    q = fromComparison(compareEdges(b, e.m_ti[0], b, e.m_ti[1], samples, continuityLimits(lim)), lim);
    q.edge = edge;
    q.faceA = faceOf(e.m_ti[0]), q.faceB = faceOf(e.m_ti[1]);
    return q;
}

std::vector<SeamQuality> polysurfaceSeams(const ON_Brep& b, const QualityLimits& lim, int samples)
{
    std::vector<SeamQuality> out;
    out.reserve(size_t(b.m_E.Count()));
    for (int i = 0; i < b.m_E.Count(); ++i) out.push_back(edgeQuality(b, i, lim, samples));
    return out;
}

std::vector<SeamQuality> seamsBetween(const ON_Brep& a, const ON_Brep& b, const QualityLimits& lim, double reach, int samples)
{
    std::vector<SeamQuality> out;
    std::vector<int> nb;
    for (int j = 0; j < b.m_E.Count(); ++j)
        if (b.m_E[j].m_ti.Count() == 1) nb.push_back(j);
    for (int i = 0; i < a.m_E.Count(); ++i) {
        const ON_BrepEdge& ea = a.m_E[i];
        if (ea.m_ti.Count() != 1) continue;
        const ON_3dPoint mid = ea.PointAt(ea.Domain().Mid());
        ON_BoundingBox box = ea.BoundingBox();
        box.m_min -= ON_3dVector(reach, reach, reach), box.m_max += ON_3dVector(reach, reach, reach);
        for (int j : nb) {
            const ON_BrepEdge& eb = b.m_E[j];
            // Card 36B: on a copy. ON_BoundingBox::Intersection makes the box itself the overlap (invalid when there is
            // none), so after the first edge of b that did not overlap every later one was missed ("do not meet along an
            // open edge" though they did).
            ON_BoundingBox overlap = box;
            if (!overlap.Intersection(eb.BoundingBox())) continue;
            if (eb.PointAt(closestParameter(eb, mid)).DistanceTo(mid) > reach) continue;
            SeamQuality q = fromComparison(compareEdges(a, ea.m_ti[0], b, eb.m_ti[0], samples, continuityLimits(lim)), lim);
            q.edge = i, q.edgeB = j;
            q.faceA = a.m_T[ea.m_ti[0]].m_li >= 0 ? a.m_L[a.m_T[ea.m_ti[0]].m_li].m_fi : -1;
            q.faceB = b.m_T[eb.m_ti[0]].m_li >= 0 ? b.m_L[b.m_T[eb.m_ti[0]].m_li].m_fi : -1;
            out.push_back(q);
        }
    }
    return out;
}

int outwardSign(const ON_Brep& b)
{
    if (b.IsSolid()) return solidFlip(b);
    // Card 58G (item 13): an open polysurface (a vase open at the top, a shell): its outside is the side most of its
    // normals face away from its middle. A vase whose normals point in was read 0 % convex and 28 % concave.
    const ON_BoundingBox box = b.BoundingBox();
    if (!box.IsValid()) return 1;
    const ON_3dPoint mid = box.Center();
    double out = 0;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* srf = f.SurfaceOf();
        if (!srf) continue;
        const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 5; ++j) {
                const double u = du.ParameterAt((i + 0.5) / 5), v = dv.ParameterAt((j + 0.5) / 5);
                ON_3dPoint p;
                ON_3dVector a, c;
                if (!srf->Ev1Der(u, v, p, a, c)) continue;
                ON_3dVector n = ON_CrossProduct(a, c);
                const double area = n.Length();
                if (!(area > 0)) continue;
                n = n / area;
                if (f.m_bRev) n = -n;
                ON_3dVector r = p - mid;
                if (!r.Unitize()) continue;
                out += (n * r) * area;
            }
    }
    return out < 0 ? -1 : 1;
}

FaceCurvature faceCurvature(const ON_Brep& b, int fi, int grid, double size, int outward)
{
    FaceCurvature r;
    if (fi < 0 || fi >= b.m_F.Count() || !b.m_F[fi].SurfaceOf()) {
        r.why = "no surface";
        return r;
    }
    const ON_BrepFace& f = b.m_F[fi];
    const ON_Surface& s = *f.SurfaceOf();
    const int sign = (f.m_bRev ? -1 : 1) * (outward ? outward : solidFlip(b));
    const FaceDomain d = domainOf(b, fi);
    const double fsize = faceSize(b, fi);
    if (size <= 0) size = fsize;
    const double kflat = 1e-3 / size;
    grid = std::clamp(grid, 3, 60);
    // 0 not measured, then per point: its two curvatures.
    struct Pt {
        bool ok = false;
        double k1 = 0, k2 = 0;
        ON_3dPoint p;
    };
    std::vector<Pt> pts(size_t(grid * grid));
    bool first = true;
    double kmaxAbs = 0, kminAbsMax = 0;  // the largest curvature; the largest of the smaller ones (for radiusMax)
    double smallestMinor = ON_DBL_MAX;
    int counts[6] = {0, 0, 0, 0, 0, 0};  // convex, concave, saddle, single, flat, single-concave share counted in single
    int singleConvex = 0, singleConcave = 0;
    for (int i = 0; i < grid; ++i)
        for (int j = 0; j < grid; ++j) {
            const double u = d.u.ParameterAt((i + 0.5) / grid), v = d.v.ParameterAt((j + 0.5) / grid);
            if (!d.inside(u, v)) continue;
            SurfacePoint sp;
            double k1 = 0, k2 = 0;
            if (!evalAt(s, u, v, sp) || !principal(sp, sign, k1, k2)) continue;
            if (std::abs(k2) > std::abs(k1)) std::swap(k1, k2);  // k1 the larger in size
            Pt& q = pts[size_t(i * grid + j)];
            q.ok = true, q.k1 = k1, q.k2 = k2, q.p = sp.p;
            ++r.samples;
            const double gauss = k1 * k2, mean = 0.5 * (k1 + k2);
            if (first || gauss < r.gaussMin) r.gaussMin = gauss, r.gaussMinAt = sp.p;
            if (first || gauss > r.gaussMax) r.gaussMax = gauss, r.gaussMaxAt = sp.p;
            if (first || mean < r.meanMin) r.meanMin = mean;
            if (first || mean > r.meanMax) r.meanMax = mean;
            first = false;
            if (std::abs(k1) > kmaxAbs) kmaxAbs = std::abs(k1), r.radiusMinAt = sp.p;
            kminAbsMax = std::max(kminAbsMax, std::abs(k2));
            smallestMinor = std::min(smallestMinor, std::abs(k2));
            const bool flat1 = std::abs(k1) <= kflat, flat2 = std::abs(k2) <= std::max(kflat, 1e-3 * std::abs(k1));
            if (flat1) ++counts[4];
            else if (flat2) {
                ++counts[3];
                (k1 > 0 ? singleConvex : singleConcave)++;
            } else if (k1 * k2 < 0) ++counts[2];
            else if (k1 > 0) ++counts[0];
            else ++counts[1];
        }
    if (!r.samples) {
        r.why = "no point of the face could be measured (degenerate)";
        return r;
    }
    r.measured = true;
    const double n = r.samples;
    r.convex = counts[0] / n, r.concave = counts[1] / n, r.saddle = counts[2] / n, r.single = counts[3] / n, r.flat = counts[4] / n;
    r.radiusMin = kmaxAbs > kflat ? 1 / kmaxAbs : 0;
    r.radiusMax = smallestMinor > kflat ? 1 / smallestMinor : 0;
    (void)kminAbsMax;
    // Its shape: what nearly all of it is (95 %), else mixed.
    const double most = 0.95;
    if (r.flat >= most) r.shape = "flat";
    else if (r.convex + r.flat >= most && r.convex > 0) r.shape = "convex";
    else if (r.concave + r.flat >= most && r.concave > 0) r.shape = "concave";
    else if (r.saddle + r.flat >= most && r.saddle > 0) r.shape = "saddle";
    else if (r.single + r.flat >= most && singleConcave == 0) r.shape = "single-curved convex";
    else if (r.single + r.flat >= most && singleConvex == 0) r.shape = "single-curved concave";
    else if (r.single + r.flat >= most) r.shape = "single-curved wavy";  // curved one way only, convex and concave in turn
    else r.shape = "mixed";
    // Gaussian sign, small values (a curvature below kflat in one direction) counting as zero.
    auto gsign = [&](const Pt& q) {
        if (std::abs(q.k1) <= kflat || std::abs(q.k2) <= std::max(kflat, 1e-3 * std::abs(q.k1))) return 0;
        return q.k1 * q.k2 > 0 ? 1 : -1;
    };
    auto msign = [&](const Pt& q) {
        const double m = 0.5 * (q.k1 + q.k2);
        if (std::abs(m) <= kflat) return 0;
        return m > 0 ? 1 : -1;
    };
    int pos = 0, neg = 0, zero = 0;
    for (const Pt& q : pts)
        if (q.ok) (gsign(q) > 0 ? pos : gsign(q) < 0 ? neg : zero)++;
    r.gaussianSign = pos && neg ? "mixed" : pos ? "positive" : neg ? "negative" : "zero";
    if ((pos || neg) && zero && !(pos && neg)) r.gaussianSign = pos ? "positive or zero" : "negative or zero";
    // Where the sign changes: neighbours on the grid of opposite signs (Gaussian or mean).
    for (int i = 0; i < grid; ++i)
        for (int j = 0; j < grid; ++j) {
            const Pt& a = pts[size_t(i * grid + j)];
            if (!a.ok) continue;
            for (const auto [di, dj] : {std::pair{1, 0}, std::pair{0, 1}}) {
                if (i + di >= grid || j + dj >= grid) continue;
                const Pt& c = pts[size_t((i + di) * grid + j + dj)];
                if (!c.ok) continue;
                const bool g = gsign(a) * gsign(c) < 0, m = msign(a) * msign(c) < 0;
                if (!g && !m) continue;
                ++r.signChanges;
                if (r.signChangeAt.size() < 5) r.signChangeAt.push_back((a.p + c.p) / 2);
            }
        }
    const double du = d.u.Length() / grid, dv = d.v.Length() / grid;
    SurfacePoint sp;
    if (evalAt(s, d.u.Mid(), d.v.Mid(), sp)) r.spacing = std::max(sp.su.Length() * du, sp.sv.Length() * dv);
    else r.spacing = fsize / grid;
    return r;
}

FaceCurvature combineCurvature(const std::vector<FaceCurvature>& faces)
{
    FaceCurvature r;
    double n = 0;
    double conv = 0, conc = 0, sad = 0, sing = 0, fl = 0;
    bool anyMax = true;
    std::vector<std::string> shapes, signs;
    for (const FaceCurvature& f : faces) {
        if (!f.measured) continue;
        if (!r.measured || f.gaussMin < r.gaussMin) r.gaussMin = f.gaussMin, r.gaussMinAt = f.gaussMinAt;
        if (!r.measured || f.gaussMax > r.gaussMax) r.gaussMax = f.gaussMax, r.gaussMaxAt = f.gaussMaxAt;
        if (!r.measured || f.meanMin < r.meanMin) r.meanMin = f.meanMin;
        if (!r.measured || f.meanMax > r.meanMax) r.meanMax = f.meanMax;
        if (f.radiusMin > 0 && (r.radiusMin <= 0 || f.radiusMin < r.radiusMin)) r.radiusMin = f.radiusMin, r.radiusMinAt = f.radiusMinAt;
        if (f.radiusMax <= 0) anyMax = false;
        else r.radiusMax = std::max(r.radiusMax, f.radiusMax);
        r.measured = true;
        r.samples += f.samples;
        r.spacing = std::max(r.spacing, f.spacing);
        r.signChanges += f.signChanges;
        for (const auto& p : f.signChangeAt)
            if (r.signChangeAt.size() < 5) r.signChangeAt.push_back(p);
        conv += f.convex * f.samples, conc += f.concave * f.samples, sad += f.saddle * f.samples, sing += f.single * f.samples, fl += f.flat * f.samples;
        n += f.samples;
        if (std::find(shapes.begin(), shapes.end(), f.shape) == shapes.end()) shapes.push_back(f.shape);
        if (std::find(signs.begin(), signs.end(), f.gaussianSign) == signs.end()) signs.push_back(f.gaussianSign);
    }
    if (!r.measured) {
        r.why = "no face could be measured";
        return r;
    }
    if (!anyMax) r.radiusMax = 0;
    r.convex = conv / n, r.concave = conc / n, r.saddle = sad / n, r.single = sing / n, r.flat = fl / n;
    // Flat faces do not make a curved object mixed.
    shapes.erase(std::remove(shapes.begin(), shapes.end(), std::string("flat")), shapes.end());
    r.shape = shapes.empty() ? "flat" : shapes.size() == 1 ? shapes[0] : "mixed";
    signs.erase(std::remove(signs.begin(), signs.end(), std::string("zero")), signs.end());
    r.gaussianSign = signs.empty() ? "zero" : signs.size() == 1 ? signs[0] : "mixed";
    return r;
}

Fairness faceFairness(const ON_Brep& b, int fi, int sections, int perSection)
{
    Fairness f;
    if (fi < 0 || fi >= b.m_F.Count() || !b.m_F[fi].SurfaceOf()) {
        f.why = "no surface";
        return f;
    }
    const ON_Surface& s = *b.m_F[fi].SurfaceOf();
    const FaceDomain d = domainOf(b, fi);
    sections = std::clamp(sections, 1, 50);
    perSection = std::clamp(perSection, 8, 1000);
    for (int dir = 0; dir < 2; ++dir)
        for (int i = 0; i < sections; ++i) {
            const double fixed = (dir == 0 ? d.v : d.u).ParameterAt((i + 0.5) / sections);
            std::vector<double> k;
            std::vector<ON_3dPoint> p;
            auto flush = [&] {
                if (k.size() >= 5) addScan(f, scan(k, p), p[p.size() / 2]);
                k.clear(), p.clear();
            };
            for (int j = 0; j < perSection; ++j) {
                const double t = (dir == 0 ? d.u : d.v).ParameterAt(double(j) / (perSection - 1));
                const double u = dir == 0 ? t : fixed, v = dir == 0 ? fixed : t;
                SurfacePoint sp;
                if (!d.inside(u, v) || !evalAt(s, u, v, sp)) {
                    flush();
                    continue;
                }
                // The normal curvature along the section (the iso-curve's direction).
                const ON_3dVector& d1 = dir == 0 ? sp.su : sp.sv;
                const ON_3dVector& d2 = dir == 0 ? sp.suu : sp.svv;
                const double len2 = d1 * d1;
                if (len2 <= 0) {
                    flush();
                    continue;
                }
                k.push_back((d2 * sp.n) / len2);
                p.push_back(sp.p);
                ++f.samples;
            }
            flush();
        }
    if (!f.sections) {
        f.why = "no section of the face could be measured";
        return f;
    }
    f.measured = true;
    f.variation /= f.sections;
    return f;
}

Fairness curveFairness(const ON_Curve& c, int samples)
{
    Fairness f;
    samples = std::clamp(samples, 16, 5000);
    const ON_Interval dom = c.Domain();
    ON_Plane plane;
    const bool planar = c.IsPlanar(&plane);
    std::vector<double> k;
    std::vector<ON_3dPoint> p;
    std::vector<ON_3dVector> kv;
    double most = 0;
    for (int i = 0; i < samples; ++i) {
        const double t = dom.ParameterAt(double(i) / (samples - 1));
        ON_3dPoint pt;
        ON_3dVector d1, d2;
        if (!c.Ev2Der(t, pt, d1, d2)) continue;
        ON_3dVector T, K;
        if (!ON_EvCurvature(d1, d2, T, K)) continue;
        double kk = K.Length();
        if (planar && ON_CrossProduct(T, K) * plane.zaxis < 0) kk = -kk;
        most = std::max(most, K.Length());
        k.push_back(kk);
        kv.push_back(K);
        p.push_back(pt);
        ++f.samples;
    }
    // Not planar: the side counted positive follows the curvature vector from one clear value to the next.
    if (!planar) {
        ON_3dVector ref = ON_3dVector::ZeroVector;
        for (size_t i = 0; i < k.size(); ++i) {
            if (kv[i].Length() <= 0.02 * most) continue;
            if (!ref.IsZero() && kv[i] * ref < 0) k[i] = -k[i];
            ref = k[i] >= 0 ? kv[i] : -kv[i];
        }
    }
    if (k.size() < 5) {
        f.why = "the curve could not be measured";
        return f;
    }
    addScan(f, scan(k, p), p[p.size() / 2]);
    f.measured = true;
    return f;
}

Fairness combineFairness(const std::vector<Fairness>& parts)
{
    Fairness f;
    double sum = 0;
    for (const Fairness& x : parts) {
        if (!x.measured) continue;
        f.measured = true;
        f.sections += x.sections;
        f.inflections += x.inflections;
        f.sectionsWithInflections += x.sectionsWithInflections;
        if (x.mostInflections > f.mostInflections) f.mostInflections = x.mostInflections, f.mostAt = x.mostAt;
        for (const auto& p : x.inflectionAt)
            if (f.inflectionAt.size() < 10) f.inflectionAt.push_back(p);
        sum += x.variation * x.sections;
        if (x.worstVariation > f.worstVariation) f.worstVariation = x.worstVariation, f.worstAt = x.worstAt;
        f.samples += x.samples;
    }
    if (f.sections) f.variation = sum / f.sections;
    else f.why = "nothing could be measured";
    return f;
}

DraftResult draftOf(const ON_Brep& b, const ON_3dVector& pullGiven, double limit, int grid)
{
    DraftResult r;
    const ON_3dVector pull = unitOf(pullGiven);
    if (pull.IsZero()) {
        r.why = "the pull direction is zero";
        return r;
    }
    grid = std::clamp(grid, 2, 40);
    const int flip = solidFlip(b);
    int below = 0;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        if (!s) continue;
        const FaceDomain d = domainOf(b, fi);
        bool faceBelow = false;
        for (int i = 0; i < grid; ++i)
            for (int j = 0; j < grid; ++j) {
                const double u = d.u.ParameterAt((i + 0.5) / grid), v = d.v.ParameterAt((j + 0.5) / grid);
                if (!d.inside(u, v)) continue;
                SurfacePoint sp;
                if (!evalAt(*s, u, v, sp)) continue;
                const ON_3dVector n = sp.n * double((f.m_bRev ? -1 : 1) * flip);
                const double a = std::abs(std::asin(std::clamp(n * pull, -1.0, 1.0)) * kDeg);
                ++r.samples;
                if (a < r.minDraft) r.minDraft = a, r.minAt = sp.p, r.minFace = fi;
                r.maxDraft = std::max(r.maxDraft, a);
                if (limit > 0 && a < limit) ++below, faceBelow = true;
            }
        if (faceBelow) r.facesBelow.push_back(fi);
    }
    if (!r.samples) {
        r.why = "no face could be measured";
        return r;
    }
    r.measured = true;
    r.belowShare = double(below) / r.samples;
    return r;
}

SurfaceStructure surfaceStructure(const ON_Brep& b, int fi)
{
    SurfaceStructure r;
    if (fi < 0 || fi >= b.m_F.Count() || !b.m_F[fi].SurfaceOf()) return r;
    const ON_Surface& s = *b.m_F[fi].SurfaceOf();
    r.trimmed = !b.FaceIsSurface(fi);
    r.closedU = s.IsClosed(0), r.closedV = s.IsClosed(1);
    ON_NurbsSurface n;
    if (!s.GetNurbForm(n)) return r;
    r.degreeU = n.Degree(0), r.degreeV = n.Degree(1);
    r.pointsU = n.CVCount(0), r.pointsV = n.CVCount(1);
    r.rational = n.IsRational();
    r.spansU = n.SpanCount(0), r.spansV = n.SpanCount(1);
    // Kinks: interior knots of full multiplicity where the normals on the two sides differ (more than 2 degrees).
    for (int dir = 0; dir < 2; ++dir) {
        const int deg = n.Degree(dir), kc = n.KnotCount(dir);
        const double* knot = n.Knot(dir);
        const ON_Interval dom = n.Domain(dir), other = n.Domain(1 - dir);
        for (int i = deg; i < kc - deg;) {
            int m = 1;
            while (i + m < kc - deg + 1 && i + m < kc && knot[i + m] == knot[i]) ++m;
            const double t = knot[i];
            if (m >= deg && t > dom[0] && t < dom[1]) {
                double worst = 0;
                for (int k = 0; k < 5; ++k) {
                    const double o = other.ParameterAt((k + 0.5) / 5);
                    const double u = dir == 0 ? t : o, v = dir == 0 ? o : t;
                    double a[9], c[9];
                    // Quadrants: 1 (+u, +v), 2 (-u, +v), 4 (+u, -v).
                    if (!n.Evaluate(u, v, 1, 3, a, 1, nullptr) || !n.Evaluate(u, v, 1, 3, c, dir == 0 ? 2 : 4, nullptr)) continue;
                    const ON_3dVector na = ON_CrossProduct(ON_3dVector(a + 3), ON_3dVector(a + 6));
                    const ON_3dVector nc = ON_CrossProduct(ON_3dVector(c + 3), ON_3dVector(c + 6));
                    worst = std::max(worst, angleDeg(na, nc));
                }
                if (worst > 2) ++r.kinks;
            }
            i += m;
        }
    }
    return r;
}

// ---- card 67B: highlight lines ----------------------------------------------------------------------------------

HighlightFlow highlightFlow(const ON_Brep& b, int fi, const ON_3dVector& alongIn, const ON_3dVector& upIn, double period, int grid, double wobble,
                            double curvatureShare)
{
    HighlightFlow r;
    if (fi < 0 || fi >= b.m_F.Count() || !b.m_F[fi].SurfaceOf()) return r.why = "no such face", r;
    const ON_Surface& s = *b.m_F[fi].SurfaceOf();
    const FaceDomain d = domainOf(b, fi);
    const int sign = solidFlip(b) * (b.m_F[fi].m_bRev ? -1 : 1);
    const ON_3dVector along = unitOf(alongIn);
    const ON_3dVector a = unitOf(upIn - (upIn * along) * along);
    if (a.Length() < 0.5) return r.why = "the lights' direction and up are the same", r;
    const ON_3dVector c = ON_CrossProduct(along, a);
    const int n = std::max(8, grid);
    // The highlight's value on the grid (NaN off the face, or where the normal runs along the lights).
    std::vector<std::vector<double>> h(size_t(n + 1), std::vector<double>(size_t(n + 1), std::nan("")));
    std::vector<std::vector<ON_3dPoint>> pt(size_t(n + 1), std::vector<ON_3dPoint>(size_t(n + 1), ON_3dPoint::UnsetPoint));
    double lo = 1e300, hi = -1e300;
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= n; ++j) {
            const double u = d.u.ParameterAt(double(i) / n), v = d.v.ParameterAt(double(j) / n);
            if (!d.inside(u, v)) continue;
            SurfacePoint sp;
            if (!evalAt(s, u, v, sp)) continue;
            const ON_3dVector nn = sp.n * double(sign);
            const double x = nn * a, y = nn * c;
            // Faces looking along the lights (a windscreen, a nose) show the strip lights barely: their value is touchy
            // and not read.
            if (std::hypot(x, y) < 0.6) continue;
            h[size_t(i)][size_t(j)] = std::atan2(y, x) * 180.0 / ON_PI;
            pt[size_t(i)][size_t(j)] = sp.p;
            ++r.samples;
        }
    if (r.samples < 4) return r.why = "too few points on the face", r;
    // How fast the value changes across each grid point, per sample, along u (0) and along v (1): a row running along a
    // tight feature line (a crease the stripes bunch on) is not read there, its value too touchy to say anything.
    auto diff = [](double a, double b) {
        double d = b - a;
        while (d > 180) d -= 360;
        while (d < -180) d += 360;
        return std::fabs(d);
    };
    auto rate = [&](int i, int j, int dir) {
        double best = 0;
        for (int s : {-1, 1}) {
            const int a = dir == 0 ? i + s : i, b = dir == 0 ? j : j + s;
            if (a < 0 || b < 0 || a > n || b > n) continue;
            const double v0 = h[size_t(i)][size_t(j)], v1 = h[size_t(a)][size_t(b)];
            if (!std::isnan(v0) && !std::isnan(v1)) best = std::max(best, diff(v0, v1));
        }
        return best;
    };
    // Along each grid row (both ways): the value unwrapped; its turning points with how far it turns back (within six
    // samples either side); two turning points in a row, each turning back more than `wobble`, are one wobble.
    auto row = [&](int k, bool alongU) {
        std::vector<double> vals;
        std::vector<ON_3dPoint> ps;
        // A row riding a feature line: steep across for most of its length (a bump is steep only where it is).
        int steep = 0, valid = 0;
        for (int t = 0; t <= n; ++t) {
            const double x = alongU ? h[size_t(t)][size_t(k)] : h[size_t(k)][size_t(t)];
            if (std::isnan(x)) continue;
            ++valid;
            steep += (alongU ? rate(t, k, 1) : rate(k, t, 0)) > 25;
        }
        const bool feature = valid > 0 && steep > valid / 3;
        for (int t = 0; t <= n; ++t) {
            double x = alongU ? h[size_t(t)][size_t(k)] : h[size_t(k)][size_t(t)];
            if (feature && !std::isnan(x) && (alongU ? rate(t, k, 1) : rate(k, t, 0)) > 25) x = std::nan("");
            const ON_3dPoint q = alongU ? pt[size_t(t)][size_t(k)] : pt[size_t(k)][size_t(t)];
            double y = x;
            if (!std::isnan(x) && !vals.empty() && !std::isnan(vals.back())) {
                while (y - vals.back() > 180) y -= 360;
                while (vals.back() - y > 180) y += 360;
                // Faster than the grid can follow (a tight feature line, a trailing edge): the run is cut there, so
                // the turn is not read as the line coming back.
                if (std::fabs(y - vals.back()) > 40) {
                    vals.push_back(std::nan(""));
                    ps.push_back(q);
                }
            }
            vals.push_back(y);
            ps.push_back(q);
        }
        size_t i = 0;
        while (i < vals.size()) {
            while (i < vals.size() && std::isnan(vals[i])) ++i;
            size_t j = i;
            while (j < vals.size() && !std::isnan(vals[j])) ++j;
            if (j - i >= 5) {
                ++r.rows;
                for (size_t q = i; q < j; ++q) lo = std::min(lo, vals[q]), hi = std::max(hi, vals[q]);
                struct Turn {
                    size_t at;
                    bool peak;
                    double back;
                };
                std::vector<Turn> turns;
                for (size_t m = i + 1; m + 1 < j; ++m) {
                    const double dl = vals[m] - vals[m - 1], dr = vals[m + 1] - vals[m];
                    if (dl * dr >= 0 || std::fabs(dl) + std::fabs(dr) < 1e-9) continue;
                    const bool peak = dl > 0;
                    double left = vals[m], right = vals[m];
                    for (size_t q = m > i + 6 ? m - 6 : i; q < m; ++q) left = peak ? std::min(left, vals[q]) : std::max(left, vals[q]);
                    for (size_t q = m + 1; q < std::min(j, m + 7); ++q) right = peak ? std::min(right, vals[q]) : std::max(right, vals[q]);
                    turns.push_back({m, peak, std::min(std::fabs(vals[m] - left), std::fabs(vals[m] - right))});
                }
                // Two turning points close together: the line snakes (a single wide crest is the shape turning).
                for (size_t t = 0; t + 1 < turns.size(); ++t)
                    if (turns[t].peak != turns[t + 1].peak && turns[t + 1].at - turns[t].at <= 16 && turns[t].back > wobble && turns[t + 1].back > wobble) {
                        ++r.wobbles;
                        const ON_3dPoint p0 = ps[turns[t].at], p1 = ps[turns[t + 1].at];
                        r.spots.push_back({"wobble", (p0 + p1) / 2, std::min(turns[t].back, turns[t + 1].back)});
                        ++t;
                    }
            }
            i = j;
        }
    };
    for (int k = 0; k <= n; ++k) {
        row(k, true);
        row(k, false);
    }
    r.range = hi > lo ? hi - lo : 0;
    r.stripes = period > 0 ? int(r.range / period) : 0;
    // Interior knot lines: the tangent planes and the curvatures across them from the two sides compared.
    ON_NurbsSurface ns;
    if (s.GetNurbForm(ns)) {
        for (int dir = 0; dir < 2; ++dir) {
            const int deg = ns.Degree(dir), kc = ns.KnotCount(dir);
            const double* knot = ns.Knot(dir);
            const ON_Interval dom = ns.Domain(dir), other = ns.Domain(1 - dir);
            for (int i = 0; i < kc;) {
                int m = 1;
                while (i + m < kc && knot[i + m] == knot[i]) ++m;
                const double t = knot[i];
                // A cubic stays curvature continuous across a single knot: only repeated ones can break.
                if (m >= deg - 1 && t > dom[0] + 1e-9 && t < dom[1] - 1e-9) {
                    double worstA = 0, worstK = 0;
                    ON_3dPoint atA = ON_3dPoint::UnsetPoint, atK = ON_3dPoint::UnsetPoint;
                    for (int k = 0; k < 12; ++k) {
                        const double o = other.ParameterAt((k + 0.5) / 12);
                        const double u = dir == 0 ? t : o, v = dir == 0 ? o : t;
                        if (!d.inside(u, v)) continue;
                        double e1[18], e2[18];
                        // Quadrants: 1 (+u, +v), 2 (-u, +v), 4 (+u, -v).
                        if (!ns.Evaluate(u, v, 2, 3, e1, 1, nullptr) || !ns.Evaluate(u, v, 2, 3, e2, dir == 0 ? 2 : 4, nullptr)) continue;
                        auto across = [&](const double* e, ON_3dVector& nrm) {
                            const ON_3dVector su(e + 3), sv(e + 6), suu(e + 9), svv(e + 15);
                            nrm = unitOf(ON_CrossProduct(su, sv));
                            const ON_3dVector d1 = dir == 0 ? su : sv, d2 = dir == 0 ? suu : svv;
                            const double l2 = d1 * d1;
                            return l2 > 0 ? (d2 * nrm) / l2 : 0.0;
                        };
                        ON_3dVector n1, n2;
                        const double k1 = across(e1, n1), k2 = across(e2, n2);
                        const double ang = angleDeg(n1, n2);
                        if (ang > worstA) worstA = ang, atA = ns.PointAt(u, v);
                        const double big = std::max(std::fabs(k1), std::fabs(k2));
                        if (big > 1e-9) {
                            const double share = std::fabs(k1 - k2) / big;
                            if (share > worstK) worstK = share, atK = ns.PointAt(u, v);
                        }
                    }
                    if (worstA > 1.0) {
                        ++r.breaks;
                        r.spots.push_back({"break", atA, worstA});
                    } else if (worstK > curvatureShare) {
                        ++r.kinks;
                        r.spots.push_back({"kink", atK, worstK});
                    }
                }
                i += m;
            }
        }
    }
    std::stable_sort(r.spots.begin(), r.spots.end(), [](const HighlightSpot& x, const HighlightSpot& y) {
        auto rank = [](const std::string& k) { return k == "break" ? 0 : k == "kink" ? 1 : 2; };
        return rank(x.kind) != rank(y.kind) ? rank(x.kind) < rank(y.kind) : x.size > y.size;
    });
    if (r.spots.size() > 12) r.spots.resize(12);
    r.measured = true;
    return r;
}

}  // namespace dn
