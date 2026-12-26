// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61B: the hard-surface moves (boss, rib, emboss, the curved and repeated recess) and the measures that read them
// (FormMovesHard.h). The moves only call existing commands; the measures look at the shape from outside (rays at a
// coarse closed mesh) or at its faces and edges.
#include "core/FormMovesHard.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>

#include "core/BoundingBox.h"
#include "core/ControlPoints.h"
#include "core/DynamicSymmetry.h"
#include "core/FormStyle.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/Proportion.h"
#include "core/SurfaceTools.h"

namespace dn::form {

namespace {

std::string num(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.6g", std::fabs(v) < 1e-12 ? 0.0 : v);
    return buf;
}

std::string pt(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

const char* axisName(int a) { return a == 0 ? "x" : a == 1 ? "y" : "z"; }

// The calls of one operation, numbered from 1 as "$N" names them.
struct Calls {
    std::vector<IntentStep> v;
    int run(const std::string& line)
    {
        Json a = Json::object();
        a.set("command", Json::string(line));
        v.push_back({"run_command", a});
        return int(v.size());
    }
    int select(const std::vector<std::string>& refs)
    {
        Json a = Json::object();
        Json arr = Json::array();
        for (const std::string& r : refs) arr.push(Json::string(r));
        a.set("ids", arr);
        v.push_back({"select", a});
        return int(v.size());
    }
    int enter()
    {
        Json a = Json::object();
        a.set("key", Json::string("Enter"));
        v.push_back({"send_input", a});
        return int(v.size());
    }
};
std::string ref(int call) { return "$" + std::to_string(call); }
std::string refAll(int call) { return "$" + std::to_string(call) + "*"; }

// An axis-aligned box as the Box command takes it (two corners of the base, then the height).
std::string boxLine(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    return "Box " + pt(lo) + " " + pt(ON_3dPoint(hi.x, hi.y, lo.z)) + " " + num(hi.z - lo.z);
}

// Whether the shape takes a scale along one axis (ScaleNU): a trimmed face on a circle-based surface (a fillet, a
// cylinder's piece) does not, so its copies are scaled alike in all three directions instead.
bool takesScaleNU(const MoveShape& s)
{
    if (!s.brep) return false;
    ON_Brep b(*s.brep);
    return bakeToNurbs(b);
}

// A copy of the target scaled about the box's middle by f (per axis), or by `uniform` in all directions when the
// shape cannot take a scale along one axis: its call number (the copy is "$N").
int scaledCopy(Calls& c, const MoveShape& s, const double f[3], double uniform, bool* alike = nullptr)
{
    c.select({"$target"});
    const int copy = c.run("Copy InPlace=Yes");
    c.select({ref(copy)});
    const bool nu = takesScaleNU(s);
    if (alike) *alike = !nu;
    if (nu) c.run("ScaleNU " + pt(s.box.Center()) + " " + num(f[0]) + "," + num(f[1]) + "," + num(f[2]));
    else c.run("Scale " + pt(s.box.Center()) + " " + num(uniform));
    return copy;
}

// The two axes a face "on top" is laid out along: the longer horizontal side first.
void planAxes(const MoveShape& s, int& a, int& b)
{
    a = s.side[0] >= s.side[1] ? 0 : 1;
    b = 1 - a;
}

// ---- rays at the shape

struct Hit {
    ON_3dPoint p;
    ON_3dVector n;
    double t = 0;
};

bool rayTri(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double& t)
{
    const ON_3dVector e1 = b - a, e2 = c - a;
    const ON_3dVector p = ON_CrossProduct(d, e2);
    const double det = e1 * p;
    // A sliver (two corners nearly together, as at a sphere's pole) gives nothing to trust.
    if (std::fabs(det) <= 1e-9 * e1.Length() * e2.Length() * d.Length()) return false;
    const double inv = 1 / det;
    const ON_3dVector s = o - a;
    const double u = (s * p) * inv;
    if (u < -1e-9 || u > 1 + 1e-9) return false;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = (d * q) * inv;
    if (v < -1e-9 || u + v > 1 + 1e-9) return false;
    t = (e2 * q) * inv;
    return t >= 0;
}

// A coarse closed mesh of a shape, its triangles listed by where they lie along one axis (so a ray square to that
// axis only looks at the triangles near it).
struct ShapeMesh {
    std::vector<ON_3dPoint> v;
    std::vector<std::array<int, 3>> tri;
    int axis = 0;
    double lo = 0, hi = 1;
    std::vector<std::vector<int>> bins;
    bool ok() const { return !tri.empty(); }

    void build(const ON_Geometry& g, int alongAxis, int nbins, int quality = 0)
    {
        const ON_Brep* b = ON_Brep::Cast(&g);
        std::unique_ptr<ON_Brep> own;
        if (!b) {
            if (const ON_Extrusion* x = ON_Extrusion::Cast(&g)) own.reset(x->BrepForm()), b = own.get();
        }
        if (!b) return;
        ON_Mesh m = closedMesh(*b, meshQuality(*b, quality));
        const bool dbl = m.HasDoublePrecisionVertices();
        for (int i = 0; i < m.m_V.Count(); ++i) v.push_back(dbl ? m.m_dV[i] : ON_3dPoint(m.m_V[i]));
        for (int f = 0; f < m.m_F.Count(); ++f) {
            const ON_MeshFace& F = m.m_F[f];
            tri.push_back({F.vi[0], F.vi[1], F.vi[2]});
            if (F.vi[3] != F.vi[2]) tri.push_back({F.vi[0], F.vi[2], F.vi[3]});
        }
        axis = alongAxis;
        if (v.empty()) return;
        lo = hi = v[0][axis];
        for (const auto& p : v) lo = std::min(lo, p[axis]), hi = std::max(hi, p[axis]);
        bins.assign(size_t(std::max(1, nbins)), {});
        for (size_t i = 0; i < tri.size(); ++i) {
            double a = v[size_t(tri[i][0])][axis], c = a;
            for (int k = 1; k < 3; ++k) a = std::min(a, v[size_t(tri[i][k])][axis]), c = std::max(c, v[size_t(tri[i][k])][axis]);
            const int b0 = binOf(a), b1 = binOf(c);
            for (int k = b0; k <= b1; ++k) bins[size_t(k)].push_back(int(i));
        }
    }
    int binOf(double x) const
    {
        const int n = int(bins.size());
        if (hi <= lo) return 0;
        return std::clamp(int((x - lo) / (hi - lo) * n), 0, n - 1);
    }
    // The first place the ray (from, toward `to`) meets the mesh; the normal faces the ray's start. `atAxis`: the ray
    // stays at this coordinate along the mesh's axis (only that bin is looked at), NaN: all triangles.
    std::optional<Hit> first(const ON_3dPoint& from, const ON_3dPoint& to, double atAxis = std::nan("")) const
    {
        const ON_3dVector d = to - from;
        std::optional<Hit> best;
        auto test = [&](int i) {
            const auto& t3 = tri[size_t(i)];
            double t = 0;
            if (rayTri(from, d, v[size_t(t3[0])], v[size_t(t3[1])], v[size_t(t3[2])], t) && t <= 1 && (!best || t < best->t)) {
                Hit h;
                h.t = t;
                h.p = from + t * d;
                h.n = ON_CrossProduct(v[size_t(t3[1])] - v[size_t(t3[0])], v[size_t(t3[2])] - v[size_t(t3[0])]);
                if (h.n * d > 0) h.n = -h.n;
                h.n.Unitize();
                best = h;
            }
        };
        if (std::isnan(atAxis) || bins.empty()) {
            for (size_t i = 0; i < tri.size(); ++i) test(int(i));
        } else {
            for (int i : bins[size_t(binOf(atAxis))]) test(i);
        }
        return best;
    }
};

// ---- the moves

double share(const Json& m, const char* key, double fallback) { return m.get(key) ? m.num(key) : fallback; }

// Card 61F: `cut` makes the same places into blind holes or slots pressed into the surface (perforate) instead of bosses
// standing out of it; pattern=grid lays count columns along the main direction by `rows` across it.
MoveExpansion studs(const MoveContext& c, bool cut)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    const char* opName = cut ? "perforate" : "boss";
    if (!s.brep || !s.brep->IsSolid()) return e.gap = std::string(opName) + " needs a closed polysurface", e;
    const std::string on = lower(m.str("on", "top"));
    if (on != "top" && on != "bottom" && on != "largest")
        return e.gap = std::string(opName) + " works on the top or the bottom (on=top, bottom); \"" + on + "\" is not made", e;
    const double up = on == "bottom" ? -1 : 1;
    int a = 0, b = 1;
    planAxes(s, a, b);
    double d = std::max(share(m, "size", 0.14), 0.01) * s.minDim();
    const double h = std::max(share(m, "depth", 0.08), 0.005) * s.minDim();
    const double inset = std::clamp(share(m, "margin", 0.15), 0.0, 0.45);
    const std::string pattern = lower(m.str("pattern", "row"));
    const bool rect = lower(m.str("shape", "round")) == "rect";
    // The places on the face's plan (shares along a, b).
    std::vector<std::pair<double, double>> at;
    const bool slot = lower(m.str("shape")) == "slot";
    int rows = std::clamp(int(m.num("rows", 1)), 1, 24);
    if (pattern == "corners") {
        for (double x : {inset, 1 - inset})
            for (double y : {inset, 1 - inset}) at.push_back({x, y});
    } else if (pattern == "grid") {
        // A strict grid: count columns along the main direction (at, span, divide), rows across it between the margins.
        const int count = std::clamp(int(m.num("count", 3)), 1, 48);
        for (double x : stationsOf(m, *c.style, count))
            for (int r = 0; r < rows; ++r) at.push_back({x, rows == 1 ? 0.5 : inset + (1 - 2 * inset) * double(r) / double(rows - 1)});
    } else {
        const int count = std::max(1, int(m.num("count", 1)));
        for (double x : stationsOf(m, *c.style, count)) {
            if (pattern == "pairs") at.push_back({x, inset}), at.push_back({x, 1 - inset});
            else at.push_back({x, 0.5});
        }
    }
    ShapeMesh mesh;
    mesh.build(*s.brep, 2, 1);
    if (!mesh.ok()) return e.gap = "boss: the shape could not be meshed to find its surface", e;
    Calls cl;
    std::vector<int> made;
    int missed = 0;
    // Card FORMFIX: where each lands first; then the size cut so the parts do not run into each other (dieter-rams's
    // grille on the vessel's small top: 26 holes 19 wide 8 apart, each cutter overlapping its neighbours; the Boolean of
    // them grew past 8 GB and the run was killed).
    std::vector<Hit> hits;
    // Where the places land: across the box's width, or (own) across the body's own width at each station.
    auto land = [&](const std::vector<std::pair<double, double>>* own, std::vector<Hit>& out) {
        int off = 0;
        for (size_t i = 0; i < at.size(); ++i) {
            const auto& [x, y] = at[i];
            ON_3dPoint p = s.box.Center();
            p[a] = s.box.m_min[a] + x * s.side[a];
            p[b] = s.box.m_min[b] + y * s.side[b];
            if (own && (*own)[i].second > (*own)[i].first) p[b] = (*own)[i].first + y * ((*own)[i].second - (*own)[i].first);
            ON_3dPoint from = p, to = p;
            from.z = up > 0 ? s.box.m_max.z + s.maxDim() : s.box.m_min.z - s.maxDim();
            to.z = up > 0 ? s.box.m_min.z - s.maxDim() : s.box.m_max.z + s.maxDim();
            const auto hit = mesh.first(from, to);
            if (!hit) {
                ++off;
                continue;
            }
            out.push_back(*hit);
        }
        return off;
    };
    missed = land(nullptr, hits);
    if (missed) {
        // Some places are off the body: the box's width is not the body's (a bent bar runs beside the box's middle line,
        // a blob is narrow at its ends: 15 of a grille's 26 holes missed the bar). All of them are laid across the body's
        // own width at their station instead, so the rows follow the body. With every place on the body nothing changes.
        std::vector<double> stations;
        for (const auto& [x, y] : at) stations.push_back(s.box.m_min[a] + x * s.side[a]);
        const auto own = stretchesAcross(*s.brep, a, stations, b);
        std::vector<Hit> onBody;
        if (const int off = land(&own, onBody); off < missed) {
            e.notes.push_back(std::to_string(missed) + " place(s) were off the body by the box's width: all laid across the body's own width at each station");
            hits = onBody, missed = off;
        }
    }
    if (!slot && hits.size() > 1) {
        double apart = 1e300;
        for (size_t i = 0; i < hits.size(); ++i)
            for (size_t j = i + 1; j < hits.size(); ++j) apart = std::min(apart, hits[i].p.DistanceTo(hits[j].p));
        // Square parts reach out to their corners: a diagonal apart.
        const double most = 0.8 * apart / (rect ? std::sqrt(2.0) : 1.0);
        if (d > most && most > 0) {
            e.notes.push_back(std::string(cut ? "the holes" : "the parts") + " were made " + num(most) + " across (not " + num(d) + "): " + num(apart) +
                              " apart where they land, they would have run into each other");
            d = most;
        }
    }
    if (slot && hits.size() > 1) {
        // Card 77S: slots side by side too (sci-fi's vents on the vessel's small top: five 3.98 wide landing 1.57 apart, each
        // run into by the next, their ends all in one plane: the cut did not close up, and one ragged pit is no row of slots).
        double apart = 1e300;
        for (size_t i = 0; i < hits.size(); ++i)
            for (size_t j = i + 1; j < hits.size(); ++j)
                if (const double x = std::fabs(hits[i].p[a] - hits[j].p[a]); x > 1e-3 * s.minDim()) apart = std::min(apart, x);
        if (const double most = 0.6 * apart; d > apart && most > 0) {
            e.notes.push_back("the slots were made " + num(most) + " wide (not " + num(d) + "): " + num(apart) +
                              " apart where they land, they would have run into each other");
            d = most;
        }
    }
    for (const Hit& hitAt : hits) {
        const Hit* hit = &hitAt;
        // The surface's own normal at the nearest point of the face hit (the coarse mesh's facet tilts, most at a pole).
        ON_3dVector n = hit->n;
        {
            double best = 1e300;
            for (int fi = 0; fi < s.brep->m_F.Count(); ++fi) {
                const ON_BrepFace& f = s.brep->m_F[fi];
                if (f.BoundingBox().MinimumDistanceTo(hit->p) > std::min(best, 0.05 * s.maxDim())) continue;
                double u = 0, v = 0;
                if (!f.SurfaceOf()) continue;
                const double dd = nearestOnSurface(*f.SurfaceOf(), hit->p, u, v);
                if (dd >= best) continue;
                ON_3dVector fn = f.NormalAt(u, v);
                if (f.m_bRev) fn = -fn;
                if (fn.Unitize() && fn * hit->n > 0.3) best = dd, n = fn;
            }
        }
        // Sunk into the shape far enough that its foot is inside even where the face slopes, standing h out of it; a
        // perforation the other way round: its floor h under the surface, its top well out of it.
        const double sink = 0.6 * h + 0.5 * d;
        const ON_3dPoint base = cut ? hit->p - h * n : hit->p - sink * n, top = cut ? hit->p + (0.6 * h + 0.5 * d) * n : hit->p + h * n;
        ON_Plane f(base, n);
        if (cut && slot) {
            // A slot: `size` wide along the main direction, as long across as the rows leave (less a gap of its width).
            ON_3dVector ua = s.axis(a), ub = s.axis(b);
            ua = ua - (ua * n) * n, ub = ub - (ub * n) * n;
            ua.Unitize(), ub.Unitize();
            const double len = std::max(d, (1 - 2 * inset) * s.side[b] / double(rows) - d);
            const ON_3dPoint c0 = base - 0.5 * d * ua - 0.5 * len * ub, c1 = c0 + d * ua, c2 = c1 + len * ub;
            made.push_back(cl.run("Box 3Point " + pt(c0) + " " + pt(c1) + " " + pt(c2) + " " + pt(top + (c0 - base))));
        } else if (rect) {
            const ON_3dPoint c0 = base - 0.5 * d * f.xaxis - 0.5 * d * f.yaxis, c1 = c0 + d * f.xaxis, c2 = c1 + d * f.yaxis;
            made.push_back(cl.run("Box 3Point " + pt(c0) + " " + pt(c1) + " " + pt(c2) + " " + pt(top)));
        } else {
            const double r = 0.5 * d;
            made.push_back(cl.run("Cylinder 3Point " + pt(base + r * f.xaxis) + " " + pt(base + r * f.yaxis) + " " + pt(base - r * f.xaxis) + " " + pt(top)));
        }
    }
    if (made.empty()) return e.skip = "no place on the " + on + " met the surface", e;
    if (cut) {
        cl.select({"$target"});
        cl.run("BooleanDifference");
        std::vector<std::string> sel;
        for (int k : made) sel.push_back(ref(k));
        cl.select(sel);
        cl.enter();
        e.calls = cl.v;
        e.summary = std::to_string(made.size()) + (slot ? " slots" : " holes") + " W" + num(d) + " " + num(h) + " deep pressed into the " + on + " (" + pattern +
                    (pattern == "grid" ? " " + std::to_string(made.size() / size_t(rows)) + " x " + std::to_string(rows) : std::string()) + ")";
    } else {
        std::vector<std::string> sel{"$target"};
        for (int k : made) sel.push_back(ref(k));
        cl.select(sel);
        cl.run("BooleanUnion");
        e.calls = cl.v;
        e.summary = std::to_string(made.size()) + (rect ? " square" : " round") + " boss" + (made.size() > 1 ? "es" : "") + " D" + num(d) + " h" + num(h) + " on the " + on +
                    " (" + pattern + ")";
    }
    if (missed) e.notes.push_back(std::to_string(missed) + " place(s) missed the surface and were left out");
    return e;
}

MoveExpansion boss(const MoveContext& c) { return studs(c, false); }
MoveExpansion perforate(const MoveContext& c) { return studs(c, true); }

MoveExpansion rib(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "rib needs a closed polysurface", e;
    const int A = s.axisNamed(m.str("axis"), s.longAxis);
    const std::string on = lower(m.str("on", "around"));
    const bool top = on == "top";
    const int count = std::max(1, int(m.num("count", 1)));
    const double w = std::max(share(m, "width", 0.06), 0.005) * s.minDim();
    const double h = std::max(share(m, "depth", 0.05), 0.002) * s.minDim();
    const double big = s.maxDim();
    double f[3];
    for (int k = 0; k < 3; ++k) f[k] = k == A ? 1.0 : 1 + 2 * h / std::max(s.side[k], 1e-9);
    Calls cl;
    std::vector<int> bands;
    for (double t : stationsOf(m, *c.style, count)) {
        const int copy = scaledCopy(cl, s, f, 1 + 2 * h / std::max(std::min(s.side[(A + 1) % 3], s.side[(A + 2) % 3]), 1e-9));
        ON_3dPoint lo = s.box.m_min - ON_3dVector(big, big, big), hi = s.box.m_max + ON_3dVector(big, big, big);
        const double at = s.box.m_min[A] + std::clamp(t, 0.0, 1.0) * s.side[A];
        lo[A] = at - 0.5 * w, hi[A] = at + 0.5 * w;
        if (top && A != 2) lo.z = s.box.Center().z;
        const int slab = cl.run(boxLine(lo, hi));
        cl.select({ref(copy)});
        cl.run("BooleanIntersection");
        cl.select({ref(slab)});
        bands.push_back(cl.enter());
    }
    std::vector<std::string> sel{"$target"};
    for (int k : bands) sel.push_back(refAll(k));
    cl.select(sel);
    cl.run("BooleanUnion");
    e.calls = cl.v;
    e.summary = std::to_string(count) + " rib" + (count > 1 ? "s" : "") + " " + num(w) + " wide, " + num(h) + " high, square to " + axisName(A) + (top ? ", over the top" : ", all round");
    return e;
}

// The zone of a plate or panel on the shape: along a (from t0 to t1, shares), across b (inset by margin), from the
// middle up (top) or everywhere across (around).
void zoneOf(const MoveShape& s, int a, int b, double t0, double t1, double margin, bool around, ON_3dPoint& lo, ON_3dPoint& hi)
{
    const double big = s.maxDim();
    lo = s.box.m_min - ON_3dVector(big, big, big), hi = s.box.m_max + ON_3dVector(big, big, big);
    lo[a] = s.box.m_min[a] + t0 * s.side[a], hi[a] = s.box.m_min[a] + t1 * s.side[a];
    if (!around) {
        lo[b] = s.box.m_min[b] + margin * s.side[b], hi[b] = s.box.m_max[b] - margin * s.side[b];
        lo.z = s.box.m_min.z + 0.45 * s.side[2];
    }
}

// The parts along a: count of them from `at` to 1 - at (or at + span), gap apart.
std::vector<std::pair<double, double>> partsAlong(const Json& m, const MoveShape& s, int a, int count, double gapShare, double defAt)
{
    double from = m.get("at") ? m.num("at") : defAt;
    double to = m.get("span") ? from + m.num("span") : 1 - from;
    from = std::clamp(from, 0.0, 1.0), to = std::clamp(to, from, 1.0);
    const double gap = gapShare * s.minDim() / std::max(s.side[a], 1e-9);
    const double each = (to - from - gap * (count - 1)) / count;
    std::vector<std::pair<double, double>> out;
    if (each <= 0) return out;
    for (int i = 0; i < count; ++i) out.push_back({from + i * (each + gap), from + i * (each + gap) + each});
    return out;
}

MoveExpansion emboss(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "emboss needs a closed polysurface", e;
    const std::string on = lower(m.str("on", "top"));
    const bool around = on == "around" || on == "all";
    int a = 0, b = 1;
    planAxes(s, a, b);
    if (around) a = s.axisNamed(m.str("axis"), s.longAxis), b = a == s.longAxis ? s.midAxis : s.longAxis;
    const int count = std::max(1, int(m.num("count", 1)));
    const double t = std::max(share(m, "depth", 0.04), 0.002) * s.minDim();
    const double margin = std::clamp(share(m, "margin", 0.12), 0.0, 0.45);
    const auto parts = partsAlong(m, s, a, count, std::max(share(m, "width", 0.05), 0.0), around ? 0.06 : margin);
    if (parts.empty()) return e.skip = "the plates' gaps leave no room for them", e;
    double f[3];
    for (int k = 0; k < 3; ++k) f[k] = 1 + 2 * t / std::max(s.side[k], 1e-9);
    Calls cl;
    std::vector<int> plates;
    for (const auto& [t0, t1] : parts) {
        const int copy = scaledCopy(cl, s, f, 1 + 2 * t / std::max(around ? std::min(s.side[(a + 1) % 3], s.side[(a + 2) % 3]) : s.side[2], 1e-9));
        ON_3dPoint lo, hi;
        zoneOf(s, a, b, t0, t1, margin, around, lo, hi);
        const int zone = cl.run(boxLine(lo, hi));
        cl.select({ref(copy)});
        cl.run("BooleanIntersection");
        cl.select({ref(zone)});
        plates.push_back(cl.enter());
    }
    std::vector<std::string> sel{"$target"};
    for (int k : plates) sel.push_back(refAll(k));
    cl.select(sel);
    cl.run("BooleanUnion");
    e.calls = cl.v;
    e.summary = std::to_string(parts.size()) + " raised plate" + (parts.size() > 1 ? "s" : "") + " " + num(t) + " thick " + (around ? "all round" : "on the top") +
                (parts.size() > 1 ? ", " + num(share(m, "width", 0.05) * s.minDim()) + " apart" : std::string()) + ", along " + axisName(a);
    return e;
}

// Card 77N: rays at a panel's zone from outside: down on the top, or toward the axis all round.
std::vector<std::pair<ON_3dPoint, ON_3dPoint>> raysAt(const MoveShape& s, int a, int b, double t0, double t1, double margin, bool around)
{
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> out;
    const ON_3dPoint mid = s.box.Center();
    const double big = 2 * s.maxDim();
    const int n = 6;
    for (int i = 0; i < n; ++i) {
        const double ta = t0 + (t1 - t0) * (i + 0.5) / n;
        for (int j = 0; j < (around ? 2 * n : n); ++j) {
            ON_3dPoint p = mid, q = mid;
            p[a] = q[a] = s.box.m_min[a] + ta * s.side[a];
            if (around) {
                const int u = (a + 1) % 3, w = (a + 2) % 3;
                const double ang = ON_PI * (j + 0.5) / n;
                p[u] += big * std::cos(ang), p[w] += big * std::sin(ang);
            } else {
                p[b] = q[b] = s.box.m_min[b] + (margin + (1 - 2 * margin) * (j + 0.5) / n) * s.side[b];
                p.z = s.box.m_max.z + big, q.z = s.box.m_min.z + 0.45 * s.side[2];
            }
            out.push_back({p, q});
        }
    }
    return out;
}

// Card 77N: straight-walled pockets in the flat of the top, where a layer cut did not come out: a container's neck and lip
// are narrower than the panel, and the layer shaved the neck or fell apart. Kept inside the top's own flat and off the
// walls: no deeper than a share of the material under every point of it.
MoveExpansion pocketRecess(const MoveContext& c, double d, int count, double gapShare, double margin)
{
    MoveExpansion e;
    const MoveShape& s = c.shape;
    int a = 0, b = 1;
    planAxes(s, a, b);
    ShapeMesh mesh;
    mesh.build(*s.brep, 2, 1);
    if (!mesh.ok()) return e.gap = "a panel needs a closed polysurface", e;
    const double big = s.maxDim(), top = s.box.m_max.z;
    // The flat itself first (a panel that ran on to the rounding of the rim had its edge lost in it); a domed top has none,
    // and is taken as far as it stays near level.
    double level = 1e-3 * big, upright = 0.9999;
    // How much is under a place of the plan (shares along a, b): its height and thickness; nothing where it is not the top.
    auto under = [&](double x, double y) -> std::optional<std::pair<double, double>> {
        ON_3dPoint p;
        p[a] = s.box.m_min[a] + x * s.side[a], p[b] = s.box.m_min[b] + y * s.side[b], p.z = top + big;
        const auto hit = mesh.first(p, ON_3dPoint(p.x, p.y, s.box.m_min.z - big));
        if (!hit || hit->p.z < top - level || hit->n.z < upright) return std::nullopt;
        const auto far = mesh.first(hit->p - ON_3dVector(0, 0, 1e-5 * big), ON_3dPoint(p.x, p.y, s.box.m_min.z - big));
        return std::pair<double, double>{hit->p.z, far ? hit->p.z - far->p.z : 0.0};
    };
    // The middle of the top's flat, and the widest panel round it that stays on it.
    const int n = 40;
    const std::string none = "the top has no flat wide enough for a panel (an open rim, or a narrow neck): give the face it goes in (face=), or on: around";
    double cx = 0, cy = 0, zlow = top, thick = 0, hx = 0, hy = 0;
    for (int pass = 0; pass < 2 && hx <= 0; ++pass) {
        if (pass == 1) level = std::max(0.04 * s.side[2], 0.02 * big), upright = 0.7;
        double sx = 0, sy = 0;
        double x0 = 1, x1 = 0, y0 = 1, y1 = 0;
        int on = 0;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                const double x = (i + 0.5) / n, y = (j + 0.5) / n;
                if (!under(x, y)) continue;
                ++on, sx += x, sy += y;
                x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            }
        if (on < 4) continue;
        cx = sx / on, cy = sy / on;
        for (double k = 1 - 2 * margin; k > 0.15; k *= 0.9) {
            hx = 0.5 * k * (x1 - x0), hy = 0.5 * k * (y1 - y0);
            bool all = true;
            zlow = top, thick = 1e300;
            for (int i = 0; i <= 8 && all; ++i)
                for (int j = 0; j <= 8 && all; ++j) {
                    const auto u = under(cx + hx * (i / 4.0 - 1), cy + hy * (j / 4.0 - 1));
                    if (!u) all = false;
                    else zlow = std::min(zlow, u->first), thick = std::min(thick, u->second);
                }
            if (all) break;
            hx = 0;
        }
    }
    if (hx <= 0 || !(thick > 0)) return e.skip = none, e;
    const double depth = std::min(d, kMostOfWall * thick);
    const double gap = std::min(gapShare * s.minDim() / std::max(s.side[a], 1e-9), 0.5 * 2 * hx / count), each = (2 * hx - gap * (count - 1)) / count;
    if (each * s.side[a] < 0.005 * big || depth < 1e-4 * big) return e.skip = none, e;
    Calls cl;
    std::vector<int> cutters;
    for (int i = 0; i < count; ++i) {
        ON_3dPoint lo, hi;
        lo[a] = s.box.m_min[a] + (cx - hx + i * (each + gap)) * s.side[a], hi[a] = lo[a] + each * s.side[a];
        lo[b] = s.box.m_min[b] + (cy - hy) * s.side[b], hi[b] = s.box.m_min[b] + (cy + hy) * s.side[b];
        lo.z = zlow - depth, hi.z = top + 0.1 * big;
        cutters.push_back(cl.run(boxLine(lo, hi)));
    }
    cl.select({"$target"});
    cl.run("BooleanDifference");
    std::vector<std::string> sel;
    for (int k : cutters) sel.push_back(refAll(k));
    cl.select(sel);
    cl.enter();
    e.calls = cl.v;
    e.summary = std::to_string(count) + " straight pocket" + (count > 1 ? "s" : "") + " " + num(depth) + " deep in the flat of the top (" +
                num(each * s.side[a]) + " x " + num(2 * hy * s.side[b]) + (count > 1 ? " each)" : ")");
    return e;
}

// A recessed panel cut as a layer: the zone less a shrunk copy, taken off the shape (its floor follows the surface).
MoveExpansion layerRecess(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "a curved panel needs a closed polysurface", e;
    const std::string on = lower(m.str("on", "top"));
    const bool around = on == "around" || on == "all";
    int a = 0, b = 1;
    planAxes(s, a, b);
    if (around) a = s.axisNamed(m.str("axis"), s.longAxis), b = a == s.longAxis ? s.midAxis : s.longAxis;
    const int count = std::max(1, int(m.num("count", 1)));
    double d = std::max(share(m, "depth", 0.05), 0.002) * s.minDim();
    const double margin = std::clamp(share(m, "margin", 0.15), 0.0, 0.45);
    const auto parts = partsAlong(m, s, a, count, std::max(share(m, "width", 0.06), 0.0), around ? 0.08 : margin);
    if (parts.empty()) return e.skip = "the panels' gaps leave no room for them", e;
    // Card 77N: no deeper than a share of what is behind the panel (the language's depth is a share of the whole shape: on a
    // vessel's neck it was deeper than the neck is wide, and a wall would be cut through).
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> rays;
    for (const auto& [t0, t1] : parts)
        for (const auto& r : raysAt(s, a, b, t0, t1, margin, around)) rays.push_back(r);
    if (const double behind = materialBehind(*s.brep, rays); behind > 0 && d > kMostOfWall * behind) {
        e.notes.push_back("cut " + num(kMostOfWall * behind) + " deep, not " + num(d) + ": the material behind the panel is " + num(behind) + " thick");
        d = kMostOfWall * behind;
    }
    if (m.get("pocket") && !around) return pocketRecess(c, d, count, std::max(share(m, "width", 0.06), 0.0), margin);
    double f[3];
    for (int k = 0; k < 3; ++k) f[k] = std::max(0.05, 1 - 2 * d / std::max(s.side[k], 1e-9));
    Calls cl;
    std::vector<int> cutters;
    for (const auto& [t0, t1] : parts) {
        const int inner = scaledCopy(cl, s, f, std::max(0.05, 1 - 2 * d / std::max(around ? std::min(s.side[(a + 1) % 3], s.side[(a + 2) % 3]) : s.side[2], 1e-9)));
        ON_3dPoint lo, hi;
        zoneOf(s, a, b, t0, t1, margin, around, lo, hi);
        const int zone = cl.run(boxLine(lo, hi));
        cl.select({ref(zone)});
        cl.run("BooleanDifference");
        cl.select({ref(inner)});
        cutters.push_back(cl.enter());
    }
    cl.select({"$target"});
    cl.run("BooleanDifference");
    std::vector<std::string> sel;
    for (int k : cutters) sel.push_back(refAll(k));
    cl.select(sel);
    cl.enter();
    e.calls = cl.v;
    e.summary = std::to_string(parts.size()) + " recessed panel" + (parts.size() > 1 ? "s" : "") + " " + num(d) + " deep " + (around ? "all round" : "on the top") +
                " (cut as a layer: the floor follows the surface)";
    return e;
}

}  // namespace

double materialBehind(const ON_Brep& b, const std::vector<std::pair<ON_3dPoint, ON_3dPoint>>& rays)
{
    ShapeMesh mesh;
    mesh.build(b, 2, 1);
    if (!mesh.ok()) return 0;
    const double size = b.BoundingBox().Diagonal().Length();
    std::vector<double> t;
    for (const auto& [from, to] : rays) {
        const auto hit = mesh.first(from, to);
        if (!hit) continue;
        const ON_3dPoint in = hit->p - 1e-5 * size * hit->n;
        if (const auto far = mesh.first(in, in - 2 * size * hit->n)) t.push_back(far->p.DistanceTo(hit->p));
    }
    if (t.empty()) return 0;
    std::sort(t.begin(), t.end());
    return t[t.size() / 10];
}

double ratioNamed(const std::string& name)
{
    if (name.empty()) return 0;
    if (const auto r = dn::proportion::dynamic::findRoot(name); r && r->value > 1) return r->value;
    if (const auto ref = dn::proportion::resolveSystemName(name); ref && ref->system && !ref->system->ratios.empty()) {
        for (const auto& r : ref->system->ratios)
            if (!ref->ratio.empty() && r.name == ref->ratio) return r.value;
        return ref->system->ratios.front().value;
    }
    return 0;
}

std::vector<double> stationsOf(const Json& move, const Json& style, int count, double single)
{
    count = std::max(1, count);
    double at = -1;
    if (move.get("at")) at = move.num("at");
    else if (const std::string dv = move.str("divide"); !dv.empty()) {
        const double r = ratioNamed(dv == "massing" ? dn::style::text(style, "massing", "ratio") : dv);
        if (r > 1) at = 1 / (1 + r);
    }
    std::vector<double> out;
    if (move.get("span")) {
        const double from = at >= 0 ? at : 0.5 - 0.5 * move.num("span");
        for (int i = 0; i < count; ++i) out.push_back(count == 1 ? from : from + move.num("span") * double(i) / double(count - 1));
        return out;
    }
    if (count == 1) return {at >= 0 ? at : single};
    if (at < 0) at = 1.0 / double(count + 1);
    for (int i = 0; i < count; ++i) out.push_back(at + (1 - 2 * at) * double(i) / double(count - 1));
    return out;
}

void addHardMoves(std::vector<MoveKind>& v)
{
    auto put = [&](MoveKind k) {
        for (MoveKind& x : v)
            if (x.op == k.op) {
                x = std::move(k);
                return;
            }
        v.push_back(std::move(k));
    };
    put({"boss",
         "Bosses standing out of the top (on=top, bottom) where a ray from outside meets the surface, square to it: count in a row along the main "
         "direction (at, span, divide), pattern=pairs (two rows, margin in from the sides) or corners (four); size the diameter, depth how far out (shares "
         "of the smallest dimension); shape=rect for square ones (Cylinder or Box, BooleanUnion).",
         "凸台", true, {}, boss});
    // Card 61F.
    put({"perforate",
         "Holes or slots pressed into the top (on=top, bottom) in a strict order: pattern=grid lays count columns along the main direction (at, span, "
         "divide) by `rows` across it, between the margins; row and pairs as boss. size the hole's diameter (a slot's width), depth how deep (shares of "
         "the smallest dimension); shape=slot for slots running across (Cylinder or Box, BooleanDifference).",
         "穿孔阵列（孔、槽）", true, {}, perforate});
    put({"rib",
         "Raised bands square to `axis` (long by default): count of them (at, span, divide), width and depth (how high) shares of the smallest dimension; "
         "all round, or on=top over the top half only (a spine with axis=mid). A copy grown by the height, cut to the band, joined on (Copy, ScaleNU, Box, "
         "BooleanIntersection, BooleanUnion).",
         "肋", true, {}, rib});
    put({"emboss",
         "Raised plates following the surface: count of them along the main direction, width the gap between them, depth their thickness, margin the border "
         "kept; on=top (the upper half) or around (wrapping round). A copy grown by the thickness, cut to each plate's zone, joined on.",
         "压印（凸起的板）", true, {}, emboss});
    // The recess: 61A's flat panel on the largest flat face stays (no `on`, or on=largest); on=top / around, or several
    // panels, give the layer cut (Booleans only, so it works on any shape, a curved one or one rounded by OCCT, whose
    // faces Recess cannot always wall; its floor follows the surface).
    for (MoveKind& k : v) {
        if (k.op != "recess" || !k.translate) continue;
        MoveTranslator flat = k.translate;
        k.what += " With on=top or around, or count > 1 panels: the panel is cut as a layer (a zone less a shrunk copy, Booleans only), so it works on a "
                  "curved face too and its floor follows the surface; width the gap between panels, at / span where along the main direction.";
        k.translate = [flat](const MoveContext& c) {
            const Json& m = *c.move;
            const std::string on = lower(m.str("on"));
            if (m.num("count", 1) > 1 || on == "top" || on == "around" || on == "all") return layerRecess(c);
            return flat(c);
        };
    }
}

// ---------------------------------------------------------------- measures

namespace {

struct ProfileData {
    bool ok = false;
    int axis = 0;
    std::vector<double> t, r;  // stations (shares along the long axis) and the mean distance out from the axis
    std::vector<double> size;  // the mean distance of the hits from their own middle (a bent body's sections, off the axis)
    std::vector<std::vector<double>> rk;  // the same along each of the directions round the axis (-1: missed)
    double minDim = 0;
};

// The shape seen in sections along its long axis: at each station, rays from outside toward the axis in 16
// directions; r the mean distance from the axis where they first meet the surface.
const ProfileData& profileOf(const FitShape& s)
{
    std::shared_ptr<void>& slot = s.slot("61b.profile");
    if (slot) return *static_cast<ProfileData*>(slot.get());
    auto P = std::make_shared<ProfileData>();
    slot = P;
    const ON_BoundingBox box = s.box();
    if (!box.IsValid() || !s.brep()) return *P;
    const ON_3dVector dg = box.Diagonal();
    int A = 0;
    for (int k = 1; k < 3; ++k)
        if (dg[k] > dg[A]) A = k;
    const int u = (A + 1) % 3, w = (A + 2) % 3;
    const int n = 160, K = 16;
    ShapeMesh mesh;
    mesh.build(*s.brep(), A, n, 1);
    if (!mesh.ok()) return *P;
    P->axis = A;
    P->minDim = s.side(2);
    const double R = 2 * s.side(0);
    P->rk.assign(size_t(K), std::vector<double>(size_t(n), -1));
    for (int i = 0; i < n; ++i) {
        const double t = 0.02 + 0.96 * double(i) / double(n - 1);
        ON_3dPoint c = box.Center();
        c[A] = box.m_min[A] + t * dg[A];
        double sum = 0;
        std::vector<ON_3dPoint> pts;
        int hits = 0;
        for (int k = 0; k < K; ++k) {
            const double ang = 2 * ON_PI * (k + 0.5) / K;
            ON_3dVector d = ON_3dVector::ZeroVector;
            d[u] = std::cos(ang), d[w] = std::sin(ang);
            const auto h = mesh.first(c + R * d, c, c[A]);
            if (h) sum += R * (1 - h->t), ++hits, P->rk[size_t(k)][size_t(i)] = R * (1 - h->t), pts.push_back(h->p);
        }
        P->t.push_back(t);
        P->r.push_back(hits ? sum / hits : 0);
        ON_3dPoint mid = ON_3dPoint::Origin;
        for (const ON_3dPoint& q : pts) mid += q / double(pts.size());
        double sz = 0;
        for (const ON_3dPoint& q : pts) sz += q.DistanceTo(mid) / double(pts.size());
        P->size.push_back(pts.empty() ? 0 : sz);
    }
    P->ok = true;
    return *P;
}

// Runs where the sections stand above (+1) or fall below (-1) their running median (a window of 12 % of the length)
// by more than 2 % of the shortest side, in any of the directions round the axis (a plate on the top shows only in the
// rays that meet the top); runs longer than a third of the length are not counted (a swell, not a band).
int runsOf(const ProfileData& p, int sign)
{
    if (!p.ok) return 0;
    const int n = int(p.r.size());
    const int W = std::max(2, int(0.06 * n / 0.96));
    const double tau = 0.02 * p.minDim;
    std::vector<double> res(size_t(n), 0);
    for (const std::vector<double>& r : p.rk)
        for (int i = W; i < n - W; ++i) {
            std::vector<double> win;
            bool missed = false;
            for (int j = i - W; j <= i + W; ++j) missed = missed || r[size_t(j)] < 0, win.push_back(r[size_t(j)]);
            if (missed) continue;  // a direction that misses the shape near here says nothing
            std::nth_element(win.begin(), win.begin() + W, win.end());
            const double x = r[size_t(i)] - win[size_t(W)];
            if (sign * x > sign * res[size_t(i)]) res[size_t(i)] = x;
        }
    int runs = 0, len = 0;
    for (int i = W; i <= n - W; ++i) {
        const bool in = i < n - W && sign * res[size_t(i)] > tau;
        if (in) ++len;
        else {
            if (len > 0 && len < n / 3) ++runs;
            len = 0;
        }
    }
    return runs;
}

ON_3dVector faceNormalAt(const ON_Brep& b, int fi, double u, double v)
{
    ON_3dVector n = b.m_F[fi].NormalAt(u, v);
    if (b.m_F[fi].m_bRev) n = -n;
    return n;
}

}  // namespace

void addHardMeasures(std::vector<MeasureKind>& v)
{
    auto add = [&](const char* name, const char* what, const char* unit, MeasureFn fn) { v.push_back({name, what, unit, std::move(fn)}); };
    // Whole round cylinders narrower than 0.7 of the shortest side: standing out (convex: bosses) or pressed in (concave:
    // pits, holes).
    auto rounds = [](const FitShape& s, double& val, std::string& why, bool convex) {
            const ON_Brep* b = s.brep();
            if (!b) return why = "the shape is not a polysurface", false;
            const double tol = std::max(s.tol() * 10, 1e-4 * s.side(0));
            int n = 0;
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                const ON_Surface* srf = b->m_F[fi].SurfaceOf();
                ON_Cylinder cyl;
                if (!srf || !srf->IsCylinder(&cyl, tol)) continue;
                const double r = cyl.circle.Radius();
                if (!(r > 0) || r > 0.35 * s.side(2)) continue;
                // Whole round: the face reaches round its axis (a fillet is a quarter of one).
                const ON_BoundingBox fb = b->m_F[fi].BoundingBox();
                const ON_Plane& pl = cyl.circle.plane;
                double ext[2] = {0, 0};
                for (int k = 0; k < 2; ++k) {
                    const ON_3dVector ax = k == 0 ? pl.xaxis : pl.yaxis;
                    double lo = 1e300, hi = -1e300;
                    for (int c = 0; c < 8; ++c) {
                        const double x = (fb.Corner(c & 1, (c >> 1) & 1, (c >> 2) & 1) - pl.origin) * ax;
                        lo = std::min(lo, x), hi = std::max(hi, x);
                    }
                    ext[k] = hi - lo;
                }
                if (std::min(ext[0], ext[1]) < 1.6 * r) continue;
                // Convex: the face's normal points away from its axis (a hole's wall points toward it).
                const ON_Interval du = b->m_F[fi].Domain(0), dv = b->m_F[fi].Domain(1);
                const ON_3dPoint p = b->m_F[fi].PointAt(du.Mid(), dv.Mid());
                const ON_3dVector nrm = faceNormalAt(*b, fi, du.Mid(), dv.Mid());
                const ON_Line axis(cyl.circle.plane.origin, cyl.circle.plane.origin + cyl.circle.plane.zaxis);
                double tt = 0;
                axis.ClosestPointTo(p, &tt);
                const ON_3dPoint onAxis = axis.PointAt(tt);
                if ((nrm * (p - onAxis) > 0) == convex) ++n;
            }
            val = n;
            return true;
        };
    add("bosses", "round bosses: whole convex cylinders standing out, narrower than 0.7 of the shortest side (bolts, studs, buttons)", "count",
        [rounds](const FitShape& s, double& val, std::string& why) { return rounds(s, val, why, true); });
    add("pits", "card 61F: round holes pressed in: whole concave cylinders narrower than 0.7 of the shortest side (perforations, small holes; a "
                "through hole's wall counts too)",
        "count", [rounds](const FitShape& s, double& val, std::string& why) { return rounds(s, val, why, false); });
    add("bands", "raised bands across the long side (ribs, segments): narrow runs where the sections stand out of their neighbours by more than 2 % of the shortest side",
        "count", [](const FitShape& s, double& val, std::string& why) {
            const ProfileData& p = profileOf(s);
            if (!p.ok) return why = "the shape could not be seen in sections", false;
            val = runsOf(p, +1);
            return true;
        });
    add("dips", "dips across the long side (grooves, gaps between plates): narrow runs where the sections fall below their neighbours by more than 2 % of the shortest side",
        "count", [](const FitShape& s, double& val, std::string& why) {
            const ProfileData& p = profileOf(s);
            if (!p.ok) return why = "the shape could not be seen in sections", false;
            val = runsOf(p, -1);
            return true;
        });
    add("end_taper", "the thinner end's section over the thicker end's (sections near the two ends of the long side; 1: even, 0.3: one end tapered)", "ratio",
        [](const FitShape& s, double& val, std::string& why) {
            const ProfileData& p = profileOf(s);
            if (!p.ok) return why = "the shape could not be seen in sections", false;
            double a = 0, b = 0;
            int na = 0, nb = 0;
            for (size_t i = 0; i < p.t.size(); ++i) {
                if (p.t[i] >= 0.06 && p.t[i] <= 0.16) a += p.size[i], ++na;
                if (p.t[i] >= 0.84 && p.t[i] <= 0.94) b += p.size[i], ++nb;
            }
            a = na ? a / na : 0, b = nb ? b / nb : 0;
            if (!(std::max(a, b) > 0)) return why = "no sections near the ends", false;
            val = std::min(a, b) / std::max(a, b);
            return true;
        });
    add("feature_lines", "sharp lines running along the long side (within 30 degrees of it), their length in lengths of the shape (four creases end to end: 4)", "ratio",
        [](const FitShape& s, double& val, std::string& why) {
            const ON_Brep* b = s.brep();
            if (!b) return why = "the shape is not a polysurface", false;
            const ON_BoundingBox box = s.box();
            const ON_3dVector dg = box.Diagonal();
            int A = 0;
            for (int k = 1; k < 3; ++k)
                if (dg[k] > dg[A]) A = k;
            double len = 0;
            for (int ei = 0; ei < b->m_E.Count(); ++ei) {
                const ON_BrepEdge& e = b->m_E[ei];
                if (e.m_ti.Count() != 2) continue;
                const ON_BrepTrim& t0 = b->m_T[e.m_ti[0]];
                const ON_BrepTrim& t1 = b->m_T[e.m_ti[1]];
                if (t0.FaceIndexOf() == t1.FaceIndexOf()) continue;
                const ON_3dPoint a = e.PointAtStart(), c = e.PointAtEnd();
                ON_3dVector d = c - a;
                if (!d.Unitize() || std::fabs(d[A]) < std::cos(30 * ON_PI / 180)) continue;
                // Sharp at its middle: the faces' normals more than 8 degrees apart.
                const ON_2dPoint uv0 = t0.PointAt(t0.Domain().Mid()), uv1 = t1.PointAt(t1.Domain().Mid());
                ON_3dVector n0 = faceNormalAt(*b, t0.FaceIndexOf(), uv0.x, uv0.y), n1 = faceNormalAt(*b, t1.FaceIndexOf(), uv1.x, uv1.y);
                if (!n0.Unitize() || !n1.Unitize() || std::acos(std::clamp(n0 * n1, -1.0, 1.0)) * 180 / ON_PI <= 8) continue;
                double l = 0;
                for (int k = 0; k < 16; ++k) l += e.PointAt(e.Domain().ParameterAt(k / 16.0)).DistanceTo(e.PointAt(e.Domain().ParameterAt((k + 1) / 16.0)));
                len += l;
            }
            val = s.side(0) > 0 ? len / s.side(0) : 0;
            return true;
        });
    add("detail_zone", "how gathered the small parts are: of the faces under 2 % of the surface (at least 8 of them), the most that one third of the length holds (0.33: spread evenly; 0 when there are too few)",
        "share", [](const FitShape& s, double& val, std::string& why) {
            const ON_Brep* b = s.brep();
            if (!b) return why = "the shape is not a polysurface", false;
            const ON_BoundingBox box = s.box();
            const ON_3dVector dg = box.Diagonal();
            int A = 0;
            for (int k = 1; k < 3; ++k)
                if (dg[k] > dg[A]) A = k;
            std::vector<double> area(size_t(b->m_F.Count()), 0);
            double total = 0;
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, false));
                area[size_t(fi)] = one ? brepAreaQuick(*one) : 0;
                total += area[size_t(fi)];
            }
            std::vector<double> at;
            for (int fi = 0; fi < b->m_F.Count(); ++fi)
                if (area[size_t(fi)] < 0.02 * total) at.push_back((b->m_F[fi].BoundingBox().Center()[A] - box.m_min[A]) / std::max(dg[A], 1e-12));
            if (at.size() < 8) {
                val = 0;
                return true;
            }
            std::sort(at.begin(), at.end());
            size_t most = 0;
            for (size_t i = 0, j = 0; i < at.size(); ++i) {
                while (at[i] - at[j] > 1.0 / 3.0) ++j;
                most = std::max(most, i - j + 1);
            }
            val = double(most) / double(at.size());
            return true;
        });
}

}  // namespace dn::form
