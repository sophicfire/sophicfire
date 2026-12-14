// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C6 (docs/commands/batch74_design_moves_library.md, "74C6 完成"): the solids of a roof that is a shape of its own
// (Roof.h: sectionSolid, revolvedSolid, fieldSolid, brimSolid) and its measures (roof_tilt, roof_overhang_max,
// roof_wave_count, roof_lift). The moves that place them over a building are in StyleMovesRoofShape.cpp.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <set>

#include "core/CurveTools.h"
#include "core/FlowForms.h"
#include "core/SketchModel.h"
#include "core/SurfaceTools.h"
#include "core/arch/ArchFit.h"
#include "core/arch/Roof.h"

namespace dn::arch::roof {

namespace {

// A run as curves in the plane (x, y) -> pl's (s, z): its pieces from first to last point.
bool runCurves(const ON_Plane& pl, const Run& r, std::vector<std::unique_ptr<ON_Curve>>& out, std::string& why)
{
    auto P = [&](const ON_2dPoint& q) { return pl.PointAt(q.x, q.y); };
    if (r.pts.size() < 2) return why = "a side of the section has fewer than two points", false;
    if (r.kind == Run::Kind::Polyline) {
        for (size_t i = 0; i + 1 < r.pts.size(); ++i) {
            if (r.pts[i].DistanceTo(r.pts[i + 1]) <= 1e-12) continue;
            out.push_back(std::make_unique<ON_LineCurve>(P(r.pts[i]), P(r.pts[i + 1])));
        }
        return !out.empty() || (why = "the section's side has no length", false);
    }
    if (r.kind == Run::Kind::Smooth) {
        std::vector<ON_3dPoint> pts;
        std::vector<double> t;
        double acc = 0;
        for (size_t i = 0; i < r.pts.size(); ++i) {
            if (i > 0) {
                const double d = r.pts[i].DistanceTo(r.pts[i - 1]);
                if (d <= 1e-12) continue;
                acc += d;
            }
            pts.push_back(P(r.pts[i])), t.push_back(acc);
        }
        if (pts.size() < 2 || !(acc > 0)) return why = "the section's side has no length", false;
        for (double& x : t) x /= acc;
        auto c = flow::interpolateCubic(pts, t);
        if (!c) return why = "the section's curve could not be made", false;
        out.push_back(std::move(c));
        return true;
    }
    // arcs
    if (r.pts.size() < 3 || r.pts.size() % 2 == 0) return why = "a row of arcs takes start, middle, end, middle, end ... points", false;
    for (size_t i = 0; i + 2 < r.pts.size(); i += 2) {
        ON_Arc a;
        if (!a.Create(P(r.pts[i]), P(r.pts[i + 1]), P(r.pts[i + 2]))) {
            out.push_back(std::make_unique<ON_LineCurve>(P(r.pts[i]), P(r.pts[i + 2])));
            continue;
        }
        out.push_back(std::make_unique<ON_ArcCurve>(a));
    }
    return true;
}

// The closed outline: top from its start to its end, down, the bottom back, up.
std::unique_ptr<ON_PolyCurve> closedSection(const ON_Plane& pl, const Run& top, const Run& bottom, std::string& why)
{
    std::vector<std::unique_ptr<ON_Curve>> t, b;
    if (!runCurves(pl, top, t, why) || !runCurves(pl, bottom, b, why)) return nullptr;
    auto pc = std::make_unique<ON_PolyCurve>();
    for (auto& c : t) pc->Append(c.release());
    const ON_3dPoint te = pc->PointAtEnd();
    ON_3dPoint be = b.back()->PointAtEnd(), bs = b.front()->PointAtStart();
    if (te.DistanceTo(be) > 1e-9) pc->Append(new ON_LineCurve(te, be));
    for (auto it = b.rbegin(); it != b.rend(); ++it) {
        ON_Curve* c = it->release();
        c->Reverse();
        pc->Append(c);
    }
    const ON_3dPoint ts = pl.PointAt(top.pts.front().x, top.pts.front().y);
    if (bs.DistanceTo(ts) > 1e-9) pc->Append(new ON_LineCurve(bs, ts));
    if (!pc->IsClosed()) {
        why = "the section does not close";
        return nullptr;
    }
    return pc;
}

// The flat end caps' planes cut down to their outline (extrudeCurve makes each a square as wide as the section is long,
// so a 60 m roof's box stood 60 m high), the faces' and the brep's boxes made again.
void fitCaps(ON_Brep& b)
{
    // extrudeCurve's caps lie in a plane fitted to the section, its axes turned a little in it: a 60 m long section's
    // plane, 61 x 5.5 in its own axes, stood 10 m high in the world. Each upright cap is turned in its plane so its axes
    // run level and plumb (its trims turned the other way), and cut to its outline.
    const ON_Brep before = b;
    std::set<int> curvesDone;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        ON_BrepFace& f = b.m_F[fi];
        auto* ps = ON_PlaneSurface::Cast(const_cast<ON_Surface*>(f.SurfaceOf()));
        if (!ps || f.m_li.Count() != 1) continue;
        ON_Plane& pl = ps->m_plane;
        if (std::abs(pl.zaxis.z) > 1e-6) continue;  // only upright caps
        const ON_Interval u = ps->Domain(0), v = ps->Domain(1), e0 = ps->Extents(0), e1 = ps->Extents(1);
        if (!(std::abs(u[0] - e0[0]) < 1e-9 && std::abs(u[1] - e0[1]) < 1e-9 && std::abs(v[0] - e1[0]) < 1e-9 && std::abs(v[1] - e1[1]) < 1e-9)) continue;
        // X' level in the plane, Y' up: u' = u c + v s, v' = -u s + v c with X' = c X + s Y
        ON_3dVector X2 = ON_CrossProduct(ON_3dVector::ZAxis, pl.zaxis);
        if (!X2.Unitize()) continue;
        const double c = X2 * pl.xaxis, sn = X2 * pl.yaxis;
        ON_Xform R(ON_Xform::IdentityTransformation);
        R.m_xform[0][0] = c, R.m_xform[0][1] = sn, R.m_xform[1][0] = -sn, R.m_xform[1][1] = c;
        const ON_BrepLoop& lp = b.m_L[f.m_li[0]];
        ON_BoundingBox pb;
        for (int k = 0; k < lp.m_ti.Count(); ++k) {
            ON_BrepTrim& t = b.m_T[lp.m_ti[k]];
            if (t.m_c2i < 0 || curvesDone.count(t.m_c2i)) continue;
            curvesDone.insert(t.m_c2i);
            b.m_C2[t.m_c2i]->Transform(R);
        }
        for (int k = 0; k < lp.m_ti.Count(); ++k) {
            ON_BrepTrim& t = b.m_T[lp.m_ti[k]];
            t.SetProxyCurve(b.m_C2[t.m_c2i]);
            pb.Union(t.BoundingBox());
        }
        pl.xaxis = X2, pl.yaxis = ON_CrossProduct(pl.zaxis, X2);
        pl.UpdateEquation();
        if (!pb.IsValid()) continue;
        ps->SetDomain(0, pb.m_min.x, pb.m_max.x), ps->SetDomain(1, pb.m_min.y, pb.m_max.y);
        ps->SetExtents(0, ps->Domain(0)), ps->SetExtents(1, ps->Domain(1));
        f.ClearBoundingBox();
    }
    b.SetTrimIsoFlags();
    b.SetTrimBoundingBoxes(false);
    if (!b.IsValid() || !b.IsSolid()) b = before;
    b.ClearBoundingBox();
}

}  // namespace

std::unique_ptr<ON_Brep> sectionSolid(const ON_Plane& pl, const Run& top, const Run& bottom, double width, double tol, std::string& why)
{
    if (!(width > tol)) return why = "the roof has no width", nullptr;
    auto pc = closedSection(pl, top, bottom, why);
    if (!pc) return nullptr;
    std::string w2;
    auto b = extrudeCurve(*pc, pl.zaxis * width, true, tol, w2);
    if (!b || !b->IsSolid()) {
        why = "the section could not be made a solid" + (w2.empty() ? std::string() : " (" + w2 + ")");
        return nullptr;
    }
    fitCaps(*b);
    return b;
}

std::unique_ptr<ON_Brep> revolvedSolid(const ON_3dPoint& centre, const Run& top, const Run& bottom, double tol, std::string& why)
{
    if (top.pts.empty() || !(top.pts.front().x > tol)) return why = "the ring needs a hole round the axis", nullptr;
    const ON_Plane pl(centre, ON_3dVector::XAxis, ON_3dVector::ZAxis);
    auto pc = closedSection(pl, top, bottom, why);
    if (!pc) return nullptr;
    std::string w2;
    auto b = revolveCurve(*pc, ON_Line(centre, centre + ON_3dVector::ZAxis), 2 * ON_PI, tol, w2);
    if (!b || !b->IsSolid()) {
        why = "the turned section is not a solid" + (w2.empty() ? std::string() : " (" + w2 + ")");
        return nullptr;
    }
    if (b->SolidOrientation() < 0) b->Flip();
    fitCaps(*b);
    return b;
}

std::unique_ptr<ON_Brep> fieldSolid(const ON_3dPoint& origin, const ON_3dVector& U, const ON_3dVector& V, double lu, double lv,
                                    const std::function<double(double, double)>& top, double thickness, int na, int nb, double tol, std::string& why)
{
    if (!(lu > tol && lv > tol && thickness > tol) || na < 4 || nb < 4) return why = "the shell has no size", nullptr;
    std::vector<std::vector<ON_3dPoint>> g(static_cast<size_t>(na), std::vector<ON_3dPoint>(static_cast<size_t>(nb)));
    for (int i = 0; i < na; ++i)
        for (int j = 0; j < nb; ++j) {
            const double a = lu * i / (na - 1), b = lv * j / (nb - 1);
            ON_3dPoint p = origin + U * a + V * b;
            p.z = top(a, b);
            g[size_t(i)][size_t(j)] = p;
        }
    auto s = flow::surfaceThroughGrid(g);
    if (!s) return why = "the shell's surface could not be made", nullptr;
    ON_NurbsSurface* raw = s.release();
    ON_Brep face;
    if (!face.Create(raw)) {
        delete raw;
        return why = "the shell's surface could not be made a face", nullptr;
    }
    auto out = extrudeBrep(face, ON_3dVector(0, 0, -thickness), tol);
    if (!out || !out->IsSolid()) return why = "the shell could not be made a solid", nullptr;
    return out;
}

std::unique_ptr<ON_Brep> brimSolid(const std::vector<ON_2dPoint>& ringIn, double z, double reach, double upturn, double thickness, int steps, double tol,
                                   std::string& why)
{
    std::vector<ON_2dPoint> ring = ringIn;
    if (ring.size() >= 2 && ring.front().DistanceTo(ring.back()) <= tol) ring.pop_back();
    const size_t n = ring.size();
    if (n < 3 || !(reach > tol) || !(thickness > tol)) return why = "the brim has no outline or reach", nullptr;
    double area = 0;
    for (size_t i = 0; i < n; ++i) area += ring[i].x * ring[(i + 1) % n].y - ring[(i + 1) % n].x * ring[i].y;
    if (area < 0) std::reverse(ring.begin(), ring.end());
    // Each corner's mitre direction (out of the ring) and how far along it a unit offset goes.
    std::vector<ON_2dVector> mit(n);
    for (size_t i = 0; i < n; ++i) {
        ON_2dVector a = ring[i] - ring[(i + n - 1) % n], b = ring[(i + 1) % n] - ring[i];
        if (!a.Unitize() || !b.Unitize()) return why = "the outline has a repeated point", nullptr;
        const ON_2dVector na(a.y, -a.x), nb(b.y, -b.x);
        ON_2dVector m = na + nb;
        if (!m.Unitize()) m = na;
        const double c = m * na;
        if (c < 0.25) return why = "the outline turns back too sharply for a brim", nullptr;
        mit[i] = m / c;
    }
    steps = std::clamp(steps, 1, 24);
    // Rings out: k = 0 at the outline (z), k = steps at the edge (z + upturn), on a quarter arc (level at the wall, turning up).
    auto ringAt = [&](int k, double dz) {
        const double f = double(k) / steps;
        const double d = reach * f, h = upturn * (1 - std::cos(f * ON_PI / 2));
        std::vector<ON_3dPoint> r(n);
        for (size_t i = 0; i < n; ++i) r[i] = ON_3dPoint(ring[i].x + mit[i].x * d, ring[i].y + mit[i].y * d, z + h + dz);
        return r;
    };
    SketchModel sm(tol, ON_PI / 180);
    std::vector<std::vector<ON_3dPoint>> T(size_t(steps) + 1), B(size_t(steps) + 1);
    for (int k = 0; k <= steps; ++k) T[size_t(k)] = ringAt(k, 0), B[size_t(k)] = ringAt(k, -thickness);
    // A face from four points, its loop turned so its normal looks the way `hint` says (out of the solid).
    auto quad = [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d, const ON_3dVector& hint) {
        std::vector<ON_3dPoint> q{a, b, c, d};
        ON_3dVector nrm = ON_CrossProduct(b - a, d - a) + ON_CrossProduct(d - c, b - c);
        if (!nrm.Unitize()) return;
        if (nrm * hint < 0) std::reverse(q.begin(), q.end()), nrm = -nrm;
        sm.addFaceRaw(q, {}, nrm);
    };
    for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        ON_2dVector e = ring[j] - ring[i];
        e.Unitize();
        const ON_3dVector out(e.y, -e.x, 0);  // the ring is counterclockwise: its outside on the right
        for (int k = 0; k < steps; ++k) {
            quad(T[k][i], T[k + 1][i], T[k + 1][j], T[k][j], ON_3dVector(0, 0, 1) - out * 0.5);
            quad(B[k][i], B[k][j], B[k + 1][j], B[k + 1][i], ON_3dVector(0, 0, -1) + out * 0.5);
        }
        quad(T[0][i], T[0][j], B[0][j], B[0][i], -out);                // the inner upright face (toward the inside)
        quad(T[steps][i], B[steps][i], B[steps][j], T[steps][j], out);  // the outer edge
    }
    auto b = sm.toBrep(nullptr, true);
    if (!b || !b->IsSolid()) return why = "the brim's faces do not close up", nullptr;
    if (b->SolidOrientation() < 0) b->Flip();
    return b;
}

// ---- measures

namespace {

namespace fit = dn::arch::fit;

bool shapedKind(const fit::Part& p) { return p.part == "roof" && (p.kind.rfind("roof plane", 0) == 0 || p.kind.rfind("wavy roof", 0) == 0); }

ON_BoundingBox tight(const ON_Geometry& g);

// The shaped roof among a building's parts: by its kind; a building read from a document has no kinds (only the parts
// its layers give), so there the roof part standing highest is taken (a flat roof's own slab then, which reads level,
// no waves, no lift).
bool shaped(const fit::Building& b, const fit::Part& p)
{
    if (p.part != "roof" || !p.geometry) return false;
    bool kinds = false;
    for (const fit::Part& q : b.parts) kinds = kinds || !q.kind.empty();
    if (kinds) return shapedKind(p);
    const fit::Part* top = nullptr;
    double best = -1e300;
    for (const fit::Part& q : b.parts)
        if (q.part == "roof" && q.geometry) {
            const double z = tight(*q.geometry).m_max.z;
            if (z > best) best = z, top = &q;
        }
    return top == &p;
}

// Points over a face: its surface sampled on a grid of its domain (trimmed planar faces of the solids here are upright,
// left out by the callers), each with the normal (out of the solid) and the bit of area round it.
struct Sample {
    ON_3dPoint p;
    ON_3dVector n;
    double area = 0;
};
std::vector<Sample> samples(const ON_BrepFace& f, int k)
{
    std::vector<Sample> out;
    const ON_Interval du = f.Domain(0), dv = f.Domain(1);
    for (int i = 0; i < k; ++i)
        for (int j = 0; j < k; ++j) {
            const double u = du.ParameterAt((i + 0.5) / k), v = dv.ParameterAt((j + 0.5) / k);
            ON_3dPoint p;
            ON_3dVector su, sv;
            if (!f.Ev1Der(u, v, p, su, sv)) continue;
            ON_3dVector n = ON_CrossProduct(su, sv);
            const double a = n.Length() * du.Length() * dv.Length() / (k * k);
            if (!n.Unitize()) continue;
            if (f.m_bRev) n = -n;
            out.push_back({p, n, a});
        }
    return out;
}

// A tight box (a curved face's control points can stand far off it).
ON_BoundingBox tight(const ON_Geometry& g)
{
    ON_BoundingBox bb;
    if (!g.GetTightBoundingBox(bb)) bb = g.BoundingBox();
    return bb;
}

const ON_Brep* brepOf(const fit::Part& p)
{
    if (!p.geometry) return nullptr;
    return ON_Brep::Cast(p.geometry.get());
}

// The walls' top (the highest top of the enclosing walls and the building's own flat roof under the shaped one), model units.
bool baseTop(const fit::Building& b, double& top)
{
    bool any = false;
    top = -1e300;
    for (const fit::Part& p : b.parts) {
        if (shaped(b, p) || !p.geometry) continue;
        const bool wall = p.part == "wall" && (p.kind.empty() || p.kind == "wall" || p.kind.rfind("wall-", 0) == 0);
        const bool flat = p.part == "roof" && p.kind == "roof";
        if (!wall && !flat) continue;
        const ON_BoundingBox bb = tight(*p.geometry);
        if (!bb.IsValid()) continue;
        top = std::max(top, bb.m_max.z), any = true;
    }
    return any;
}

std::once_flag g_measures;

}  // namespace

void registerMeasures()
{
    std::call_once(g_measures, [] {
        fit::addPartsMeasure("roof_tilt", "card 74C6: the shaped roof's (roof_plane, wavy_roof) overall tilt: its top's mean normal off upright (degrees; a sag or a butterfly level, a turned shed its slope)", "deg",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 ON_3dVector s(0, 0, 0);
                                 bool any = false;
                                 for (const fit::Part& p : b.parts) {
                                     if (!shaped(b, p)) continue;
                                     const ON_Brep* br = brepOf(p);
                                     if (!br) continue;
                                     for (int fi = 0; fi < br->m_F.Count(); ++fi)
                                         for (const Sample& q : samples(br->m_F[fi], 6))
                                             if (q.n.z > 0.2) s = s + q.n * q.area, any = true;
                                 }
                                 if (!any || !s.Unitize()) return why = "no shaped roof (roof_plane or wavy_roof)", false;
                                 v = std::acos(std::clamp(s.z, -1.0, 1.0)) * 180 / ON_PI;
                                 return true;
                             });
        fit::addPartsMeasure("roof_overhang_max", "card 74C6: the farthest the roof reaches past the walls in plan, on any side (metres; a cantilever at one end)", "m",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 ON_BoundingBox walls;
                                 bool anyShaped = false;
                                 for (const fit::Part& p : b.parts) anyShaped = anyShaped || shaped(b, p);
                                 for (const fit::Part& p : b.parts)
                                     if (p.part == "wall" && p.geometry && (p.kind.empty() || p.kind == "wall" || p.kind.rfind("wall-", 0) == 0)) walls.Union(tight(*p.geometry));
                                 if (!walls.IsValid())
                                     for (const auto& m : b.masses)
                                         if (m) walls.Union(tight(*m));
                                 if (!walls.IsValid()) return why = "no walls", false;
                                 v = 0;
                                 bool any = false;
                                 for (const fit::Part& p : b.parts) {
                                     if (anyShaped ? !shaped(b, p) : p.part != "roof") continue;
                                     const ON_Brep* br = brepOf(p);
                                     if (!br) continue;
                                     any = true;
                                     auto out = [&](const ON_3dPoint& q) {
                                         const double dx = std::max({0.0, walls.m_min.x - q.x, q.x - walls.m_max.x});
                                         const double dy = std::max({0.0, walls.m_min.y - q.y, q.y - walls.m_max.y});
                                         v = std::max(v, std::max(dx, dy) / b.metre);
                                     };
                                     for (int i = 0; i < br->m_V.Count(); ++i) out(br->m_V[i].point);
                                     for (int i = 0; i < br->m_E.Count(); ++i)
                                         for (int k = 1; k < 8; ++k) out(br->m_E[i].PointAt(br->m_E[i].Domain().ParameterAt(k / 8.0)));
                                 }
                                 return any ? true : (why = "no roof", false);
                             });
        fit::addPartsMeasure("roof_wave_count", "card 74C6: the crests of a wavy roof (wavy_roof: its top's highs along the waves; a row of vaults one each)", "count",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 v = 0;
                                 bool any = false;
                                 for (const fit::Part& p : b.parts) {
                                     if (!shaped(b, p) || (!p.kind.empty() && p.kind.rfind("wavy roof", 0) != 0)) continue;
                                     const ON_Brep* br = brepOf(p);
                                     if (!br) continue;
                                     any = true;
                                     for (int fi = 0; fi < br->m_F.Count(); ++fi) {
                                         const ON_BrepFace& f = br->m_F[fi];
                                         // up-facing faces only (the top): the normal at the middle
                                         ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
                                         if (f.m_bRev) n = -n;
                                         bool up = n.z > 0.2;
                                         if (!up) {  // a crest's middle may be level: look at a few more points
                                             for (const Sample& q : samples(f, 4)) up = up || q.n.z > 0.2;
                                             if (!up) continue;
                                             bool down = false;
                                             for (const Sample& q : samples(f, 4)) down = down || q.n.z < -0.2;
                                             if (down) continue;
                                         }
                                         int best = 0;
                                         for (int dir = 0; dir < 2; ++dir) {
                                             const int N = 97;
                                             std::vector<double> z(N);
                                             for (int i = 0; i < N; ++i) {
                                                 const double a = f.Domain(dir).ParameterAt(double(i) / (N - 1)), c = f.Domain(1 - dir).Mid();
                                                 z[size_t(i)] = (dir == 0 ? f.PointAt(a, c) : f.PointAt(c, a)).z;
                                             }
                                             // highs standing over the lows on both sides by 3 % of the face's rise
                                             std::vector<int> tops;
                                             for (int i = 1; i + 1 < N; ++i)
                                                 if (z[size_t(i)] > z[size_t(i - 1)] && z[size_t(i)] >= z[size_t(i + 1)]) tops.push_back(i);
                                             int highs = 0;
                                             const auto [zlo, zhi] = std::minmax_element(z.begin(), z.end());
                                             const double thr = std::max(0.03 * (*zhi - *zlo), 0.01 * b.metre);  // a face's own rise (a box round a curved face can stand far off it)
                                             for (size_t q = 0; q < tops.size(); ++q) {
                                                 const int i = tops[q], a0 = q > 0 ? tops[q - 1] : 0, a1 = q + 1 < tops.size() ? tops[q + 1] : N - 1;
                                                 double lo0 = z[size_t(i)], lo1 = z[size_t(i)];
                                                 for (int k = a0; k <= i; ++k) lo0 = std::min(lo0, z[size_t(k)]);
                                                 for (int k = i; k <= a1; ++k) lo1 = std::min(lo1, z[size_t(k)]);
                                                 if (z[size_t(i)] - lo0 > thr && z[size_t(i)] - lo1 > thr) ++highs;
                                             }
                                             best = std::max(best, highs);
                                         }
                                         v += best;
                                     }
                                 }
                                 return any ? true : (why = "no wavy roof", false);
                             });
        fit::addPartsMeasure("roof_lift", "card 74C6: the gap between the walls' top (or the building's own flat roof) and the shaped roof's underside at its lowest over the walls (metres)", "m",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 // the underside's lowest point over the walls (an eave drooping past them not counted)
                                 ON_BoundingBox walls;
                                 for (const fit::Part& p : b.parts)
                                     if (p.part == "wall" && p.geometry && (p.kind.empty() || p.kind == "wall" || p.kind.rfind("wall-", 0) == 0)) walls.Union(tight(*p.geometry));
                                 double low = 1e300, anyLow = 1e300;
                                 for (const fit::Part& p : b.parts) {
                                     const ON_Brep* br = shaped(b, p) ? brepOf(p) : nullptr;
                                     if (!br) continue;
                                     anyLow = std::min(anyLow, tight(*br).m_min.z);
                                     for (int fi = 0; fi < br->m_F.Count(); ++fi)
                                         for (const Sample& q : samples(br->m_F[fi], 12))
                                             if (q.n.z < -0.2 && walls.IsValid() && q.p.x >= walls.m_min.x && q.p.x <= walls.m_max.x && q.p.y >= walls.m_min.y &&
                                                 q.p.y <= walls.m_max.y)
                                                 low = std::min(low, q.p.z);
                                 }
                                 if (!(anyLow < 1e299)) return why = "no shaped roof (roof_plane or wavy_roof)", false;
                                 if (!(low < 1e299)) low = anyLow;
                                 double top = 0;
                                 if (!baseTop(b, top)) return why = "no walls", false;
                                 v = std::max(0.0, (low - top) / b.metre);
                                 return true;
                             });
    });
}

namespace {
[[maybe_unused]] const bool kRegistered = (registerMeasures(), true);
}  // namespace

}  // namespace dn::arch::roof
