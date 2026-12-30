// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61C (docs/commands/batch61_form_styles.md "61C"): the sculpture moves and measures, added to card 61A's tables
// (FormMoves.h, StyleFit.h). Each move works on any shape, by the shape's own box and sides; sizes are shares of its
// smallest side unless said. Moves an AI could make with commands are written as commands (Rotate3D, Ellipsoid and a
// Boolean, Copy, Contour and Pipe, Box cutters); the rest are made in core, said so in the answer (no single command
// stacks slices, stands a band, rebuilds a body in blocks or welds plates yet):
//   stand       the long side turned upright, resting where it rested (Rotate3D, Move)
//   lean        tipped over its long bottom edge by `angle` (Rotate3D)
//   carve       a dish or a deep blind void scooped into a face (Ellipsoid, BooleanDifference)
//   grow        a lobe swelling out of a face (Ellipsoid, BooleanUnion)
//   bridge      the shape's two far ends joined by a limb, closing it into a loop (Line, Pipe, BooleanUnion)
//   strings     taut lines across a through opening (Line, Pipe)
//   dent        scallops pressed all over (Ellipsoid cutters, BooleanDifference)
//   terrace     steps cut down into the top (Box cutters, BooleanDifference)
//   segment     cut across into pieces with gaps, along the long side: works on a thick curve too (Box cutters)
//   stack       the shape repeated along an axis with equal gaps (Copy)
//   net         the shape drawn as lines: rings and loops of its sections, piped thin (Contour, Pipe)
//   slice_stack sections stacked as slabs, each turned, swelled and shifted a little more (core; smooth: one lofted face, 59B)
//   band        a standing developable band on a curve through the plan, leaning (core)
//   fold_plate  a standing plate folded along vertical lines (core)
//   voxelize    the volume rebuilt as orthogonal blocks of a few sizes (core)
//   lattice     the volume as an open lattice of equal cells, bars on the cells' edges (core)
//   plates      plates and a beam placed by rules over the shape's box and welded together (core)
//   crumple     the shape skinned with metal panels, folded along diagonals (core: 59B's crumple)
// Proportion (48D): `rhythm` names a proportion system ("golden", "root2" ...; data/proportion_systems) whose ratio sets
// slices' and stacks' spacing. Plain C++, no Qt.
#include <algorithm>
#include <array>
#include <functional>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <random>
#include <set>

#include "core/Boolean.h"
#include "core/BoundingBox.h"
#include "core/Contour.h"
#include "core/ExtrudeVariants.h"
#include "core/FlowForms.h"
#include "core/FormMoves.h"
#include "core/FormMovesHard.h"
#include "core/FormStyle.h"
#include "core/Interrupt.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/Proportion.h"
#include "core/SplitIso.h"
#include "core/StyleFit.h"

namespace dn::form {

namespace {

std::string num(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.4g", std::fabs(v) < 1e-12 ? 0.0 : v);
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

IntentStep runStep(const std::string& line)
{
    Json a = Json::object();
    a.set("command", Json::string(line));
    return {"run_command", a};
}

IntentStep selectStep(const std::vector<Json>& ids)
{
    Json a = Json::object();
    Json arr = Json::array();
    for (const auto& v : ids) arr.push(v);
    a.set("ids", arr);
    return {"select", a};
}

IntentStep keyStep(const char* key)
{
    Json a = Json::object();
    a.set("key", Json::string(key));
    return {"send_input", a};
}

Json target() { return Json::string("$target"); }
Json ref(int call) { return Json::string("$" + std::to_string(call)); }
Json refAll(int call) { return Json::string("$" + std::to_string(call) + "*"); }

bool flag(const Json& m, const char* key, bool fallback)
{
    const Json* v = m.get(key);
    return v && v->isBool() ? v->b : fallback;
}

// 48D: the ratio of a proportion system named by `rhythm` (its first ratio above 1: golden φ, root2 √2, whole 2 ...), or a
// number written as text; `fallback` when none is named.
double rhythmRatio(const Json& m, double fallback, std::string* said = nullptr)
{
    const std::string r = m.str("rhythm");
    if (r.empty() || r == "even") return fallback;
    char* end = nullptr;
    const double v = std::strtod(r.c_str(), &end);
    if (end && *end == 0 && v > 0) return v;
    if (const auto* s = dn::proportion::findSystem(r))
        for (const auto& ratio : s->ratios)
            if (ratio.value > 1.0001) {
                if (said) *said = s->id + " (" + ratio.name + " " + num(ratio.value) + ")";
                return ratio.value;
            }
    return fallback;
}

// ---- inside tests on a closed mesh of the shape (ray parity, three skew rays, the majority)

struct Inside {
    std::vector<ON_3dPoint> v;
    std::vector<std::array<int, 3>> t;
    ON_BoundingBox box;
    explicit Inside(const ON_Brep& b)
    {
        const ON_BoundingBox bb = b.BoundingBox();
        MeshSettings s;
        s.maxDeviation = std::max(1e-4, 0.003 * bb.Diagonal().Length());
        s.maxAngle = 15;
        const ON_Mesh m = closedMesh(b, s);
        for (int i = 0; i < m.m_V.Count(); ++i) v.push_back(ON_3dPoint(m.m_V[i]));
        for (int i = 0; i < m.m_F.Count(); ++i) {
            const ON_MeshFace& f = m.m_F[i];
            t.push_back({f.vi[0], f.vi[1], f.vi[2]});
            if (f.vi[2] != f.vi[3]) t.push_back({f.vi[0], f.vi[2], f.vi[3]});
        }
        box = bb;
    }
    int crossings(const ON_3dPoint& p, const ON_3dVector& d) const
    {
        int n = 0;
        for (const auto& tri : t) {
            const ON_3dPoint& a = v[size_t(tri[0])];
            const ON_3dVector e1 = v[size_t(tri[1])] - a, e2 = v[size_t(tri[2])] - a;
            const ON_3dVector h = ON_CrossProduct(d, e2);
            const double det = e1 * h;
            if (std::fabs(det) < 1e-14) continue;
            const double f = 1.0 / det;
            const ON_3dVector s = p - a;
            const double u = f * (s * h);
            if (u < 0 || u > 1) continue;
            const ON_3dVector q = ON_CrossProduct(s, e1);
            const double w = f * (d * q);
            if (w < 0 || u + w > 1) continue;
            if (f * (e2 * q) > 0) ++n;
        }
        return n;
    }
    bool inside(const ON_3dPoint& p) const
    {
        if (t.empty() || !box.IsPointIn(p)) return false;
        static const ON_3dVector dirs[3] = {ON_3dVector(0.5773, 0.5779, 0.5767), ON_3dVector(-0.7071, 0.0123, 0.7070), ON_3dVector(0.0211, -0.8944, -0.4469)};
        int votes = 0;
        for (const auto& d : dirs) votes += crossings(p, d) % 2;
        return votes >= 2;
    }
};

// Where planes square to axis `along` (at the coordinates `at` on it) cut the shape's mesh: for each plane the cut's
// stretches across axis `w` (the cut's segments laid on that axis and merged), longest first, each with the box of the
// part of the cut in it. One body gives one stretch; two legs side by side across `w` give two. No stretch: the plane
// misses the shape. (The moves that follow a shape's own sections read them here: 25 exact sections of a lofted
// polysurface took 5 to 50 s; the mesh is within 0.3 % of the shape's diagonal, enough for a section's size and middle.)
std::vector<std::vector<CutStretch>> cutsOf(const Inside& in, int along, const std::vector<double>& at, int w)
{
    struct Seg {
        double lo, hi;
        ON_BoundingBox box;
    };
    std::vector<std::vector<Seg>> segs(at.size());
    for (const auto& tri : in.t) {
        const ON_3dPoint P[3] = {in.v[size_t(tri[0])], in.v[size_t(tri[1])], in.v[size_t(tri[2])]};
        const double lo = std::min({P[0][along], P[1][along], P[2][along]}), hi = std::max({P[0][along], P[1][along], P[2][along]});
        for (size_t k = 0; k < at.size(); ++k) {
            const double x = at[k];
            if (x < lo || x > hi) continue;
            ON_3dPoint q[2];
            int n = 0;
            for (int e = 0; e < 3 && n < 2; ++e) {
                const ON_3dPoint& A = P[e];
                const ON_3dPoint& B = P[(e + 1) % 3];
                const double da = A[along] - x, db = B[along] - x;
                if ((da > 0) == (db > 0)) continue;  // both on one side (a corner on the plane goes with the side under it)
                q[n++] = A + (da / (da - db)) * (B - A);
            }
            if (n < 2) continue;
            Seg sg;
            sg.lo = std::min(q[0][w], q[1][w]), sg.hi = std::max(q[0][w], q[1][w]);
            sg.box.Set(q[0], false);
            sg.box.Set(q[1], true);
            segs[k].push_back(sg);
        }
    }
    const double eps = 1e-6 * std::max(in.box.Diagonal().Length(), 1e-9);
    std::vector<std::vector<CutStretch>> out(at.size());
    for (size_t k = 0; k < at.size(); ++k) {
        std::sort(segs[k].begin(), segs[k].end(), [](const Seg& x, const Seg& y) { return x.lo < y.lo; });
        for (const Seg& sg : segs[k]) {
            if (!out[k].empty() && sg.lo <= out[k].back().hi + eps) {
                out[k].back().hi = std::max(out[k].back().hi, sg.hi);
                out[k].back().box.Union(sg.box);
            } else {
                CutStretch c;
                c.lo = sg.lo, c.hi = sg.hi, c.box = sg.box;
                out[k].push_back(c);
            }
        }
        std::sort(out[k].begin(), out[k].end(), [](const CutStretch& x, const CutStretch& y) { return x.hi - x.lo > y.hi - y.lo; });
    }
    return out;
}

std::unique_ptr<ON_Brep> boxBrep(const ON_3dPoint& o, ON_3dVector x, ON_3dVector y, const ON_3dVector& z)
{
    ON_3dPoint a = o;
    if (ON_CrossProduct(x, y) * z < 0) {  // keep it right-handed so the faces look out
        a = o + x;
        x = -x;
    }
    ON_3dPoint c[8] = {a, a + x, a + x + y, a + y, a + z, a + x + z, a + x + y + z, a + y + z};
    auto b = std::make_unique<ON_Brep>();
    if (!ON_BrepBox(c, b.get())) return nullptr;
    return b;
}

std::unique_ptr<ON_Brep> axisBox(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    return boxBrep(lo, ON_3dVector(hi.x - lo.x, 0, 0), ON_3dVector(0, hi.y - lo.y, 0), ON_3dVector(0, 0, hi.z - lo.z));
}

std::shared_ptr<ON_Brep> together(std::vector<std::unique_ptr<ON_Brep>>& parts)
{
    auto out = std::make_shared<ON_Brep>();
    for (auto& p : parts)
        if (p && p->m_F.Count() > 0) out->Append(*p);
    if (out->m_F.Count() == 0) return nullptr;
    return out;
}

// The union of the parts; when it cannot be made, the parts kept together (and said so).
std::shared_ptr<ON_Brep> welded(std::vector<std::unique_ptr<ON_Brep>>& parts, double tol, std::vector<std::string>& notes)
{
    std::vector<const ON_Brep*> ptrs;
    for (auto& p : parts)
        if (p) ptrs.push_back(p.get());
    if (ptrs.size() > 1) {
        BooleanResult r = booleanSets(ptrs, {}, BooleanOp::Union, tol);
        if (r.error.empty() && !r.breps.empty()) return together(r.breps);
        notes.push_back("the parts could not be joined into one solid (" + (r.error.empty() ? std::string("no result") : r.error) + "): kept as pieces that touch");
    }
    return together(parts);
}

// The shape's face centre on side `on` and its outward direction; u, v the two axes across.
struct Side {
    ON_3dPoint at;
    ON_3dVector n;
    int axis = 2, u = 0, v = 1;
    std::string name;
};

Side sideOf(const MoveShape& s, const std::string& onIn)
{
    const std::string on = lower(onIn);
    Side f;
    int a = 2;
    double sign = 1;
    if (on.empty() || on == "top") a = 2, sign = 1;
    else if (on == "bottom") a = 2, sign = -1;
    else if (on == "front") a = s.longAxis == 2 ? s.midAxis : (s.longAxis == 0 ? 1 : 0), sign = -1;
    else if (on == "back") a = s.longAxis == 2 ? s.midAxis : (s.longAxis == 0 ? 1 : 0), sign = 1;
    else if (on == "end" || on == "ends") a = s.longAxis, sign = 1;
    else if (on == "side") a = s.longAxis == 2 ? (s.midAxis) : s.longAxis, sign = -1;
    else if (on == "largest") a = s.shortAxis, sign = s.shortAxis == 2 ? 1 : -1;
    f.axis = a;
    f.u = (a + 1) % 3, f.v = (a + 2) % 3;
    if (s.side[f.v] > s.side[f.u]) std::swap(f.u, f.v);
    f.at = s.box.Center();
    f.at[a] = sign > 0 ? s.box.m_max[a] : s.box.m_min[a];
    f.n = ON_3dVector(0, 0, 0);
    f.n[a] = sign;
    f.name = on.empty() ? "top" : on;
    return f;
}

// The shape's surface point along a ray from the box centre (its outermost crossing of the mesh), for shapes whose box
// face does not touch them in the middle (a blob's side).
ON_3dPoint surfaceToward(const Inside& in, const ON_3dPoint& from, const ON_3dVector& dir, double reach)
{
    ON_3dVector d = dir;
    d.Unitize();
    ON_3dPoint best = from;
    const int n = 160;
    for (int i = 1; i <= n; ++i) {
        const ON_3dPoint p = from + d * (reach * double(i) / n);
        if (in.inside(p)) best = p;
    }
    return best;
}

// An ellipsoid with half-axis `hd` along `d` and `h1`, `h2` across it. Ellipsoid draws its first two axes in the
// construction plane, so it is drawn upright and turned onto `d` (Rotate3D). The call number of the Ellipsoid.
int ellipsoidAlong(MoveExpansion& e, const ON_3dPoint& c, ON_3dVector d, double hd, double h1, double h2)
{
    d.Unitize();
    e.calls.push_back(runStep("Ellipsoid " + pt(c) + " " + pt(c + ON_3dVector(h1, 0, 0)) + " " + pt(c + ON_3dVector(0, h2, 0)) + " " + num(hd)));
    const int id = int(e.calls.size());
    const ON_3dVector ax = ON_CrossProduct(ON_3dVector::ZAxis, d);
    if (ax.Length() > 1e-9) {
        const double ang = std::acos(std::clamp(d.z, -1.0, 1.0)) * 180 / ON_PI;
        e.calls.push_back(selectStep({ref(id)}));
        e.calls.push_back(runStep("Rotate3D " + pt(c) + " " + pt(c + ax) + " " + num(ang)));
    }
    return id;
}

// ---- the translators: commands

MoveExpansion stand(const MoveContext& c)
{
    MoveExpansion e;
    const MoveShape& s = c.shape;
    if (!s.geometry) return e.gap = "stand needs a shape", e;
    const int a = s.axisNamed(c.move->str("axis"), s.longAxis);
    if (a == 2) return e.skip = "the shape already stands on its " + std::string(a == s.longAxis ? "long" : "named") + " side", e;
    const ON_3dPoint c0 = s.box.Center();
    ON_3dPoint c1 = c0;
    c1[a == 0 ? 1 : 0] += 1;
    const double ang = a == 0 ? -90 : 90;  // x turned up about +y is -90; y turned up about +x is +90
    const double dz = s.box.m_min.z - (c0.z - 0.5 * s.side[a]);
    e.calls.push_back(selectStep({target()}));
    e.calls.push_back(runStep("Rotate3D " + pt(c0) + " " + pt(c1) + " " + num(ang)));
    if (std::fabs(dz) > 1e-9) {
        e.calls.push_back(selectStep({target()}));
        e.calls.push_back(runStep("Move 0,0,0 0,0," + num(dz)));
    }
    e.summary = std::string("stood up: the ") + axisName(a) + " side turned upright, resting on the same ground";
    return e;
}

MoveExpansion lean(const MoveContext& c)
{
    MoveExpansion e;
    const MoveShape& s = c.shape;
    if (!s.geometry) return e.gap = "lean needs a shape", e;
    const double ang = c.move->num("angle", 8);
    // Over the long horizontal bottom edge: the axis runs along the longer of x and y at the foot's middle.
    const int along = s.side[0] >= s.side[1] ? 0 : 1;
    ON_3dPoint p0 = s.box.Center();
    p0.z = s.box.m_min.z;
    ON_3dPoint p1 = p0;
    p1[along] += 1;
    e.calls.push_back(selectStep({target()}));
    e.calls.push_back(runStep("Rotate3D " + pt(p0) + " " + pt(p1) + " " + num(ang)));
    e.summary = "leaning " + num(ang) + " degrees over the foot along " + axisName(along);
    return e;
}

MoveExpansion carve(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "carve needs a closed polysurface", e;
    Side f = sideOf(s, m.str("on", "top"));
    const double size = std::clamp(m.num("size", 0.6), 0.05, 1.2);
    const double depth = std::max(m.num("depth", 0.3), 0.02) * s.minDim();
    const double au = 0.5 * size * s.side[f.u], av = 0.5 * size * s.side[f.v];
    // Where the face meets the shape: a blob's box face touches it only at one point, a box's all over. The place is the
    // face's middle, or `at` along the long side (across the face when the face is the end), from one end (0) to the other
    // (1); the surface is looked for there, from the middle of the shape's own section at that station (a blob's top is
    // lower away from its middle, and a bent body does not lie on its box's middle line: the dish hung over the surface
    // or beside the body).
    Inside in(*s.brep);
    const int k = s.longAxis == f.axis ? f.u : s.longAxis;
    ON_3dPoint from = s.box.Center();
    if (m.get("at")) from[k] = s.box.m_min[k] + std::clamp(m.num("at"), 0.0, 1.0) * s.side[k];
    if (const auto cuts = cutsOf(in, k, {from[k]}, 3 - k - f.axis); !cuts[0].empty()) {
        const ON_3dPoint mid = cuts[0].front().box.Center();
        for (int x = 0; x < 3; ++x)
            if (x != k) from[x] = mid[x];
    }
    const double toFace = f.n[f.axis] > 0 ? s.box.m_max[f.axis] - from[f.axis] : from[f.axis] - s.box.m_min[f.axis];
    const ON_3dPoint at = surfaceToward(in, from, f.n, std::max(toFace, 1e-9) * 1.05);
    // Upright (on top) its across axes are x and y; turned onto the face's normal they follow it.
    // The ellipsoid's own x goes where the turn onto the normal takes it: give that axis the size across it.
    double h1 = au, h2 = av;
    {
        ON_Xform r = ON_Xform::IdentityTransformation;
        const ON_3dVector ax = ON_CrossProduct(ON_3dVector::ZAxis, f.n);
        if (ax.Length() > 1e-9) r.Rotation(std::acos(std::clamp(f.n.z, -1.0, 1.0)), ax, ON_3dPoint::Origin);
        const ON_3dVector x = r * ON_3dVector::XAxis;
        if (std::fabs(x[f.u]) < std::fabs(x[f.v])) std::swap(h1, h2);
    }
    const int el = ellipsoidAlong(e, at, f.n, depth, h1, h2);
    e.calls.push_back(selectStep({target()}));
    e.calls.push_back(runStep("BooleanDifference"));
    e.calls.push_back(selectStep({ref(el)}));
    e.calls.push_back(keyStep("Enter"));
    e.summary = "carved a hollow " + num(2 * au) + " x " + num(2 * av) + ", " + num(depth) + " deep into the " + f.name;
    return e;
}

MoveExpansion grow(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "grow needs a closed polysurface", e;
    Side f = sideOf(s, m.str("on", "end"));
    const double L = std::max(m.num("size", 0.6), 0.05) * s.minDim();
    Inside in(*s.brep);
    ON_3dPoint from = s.box.Center();
    if (m.get("at")) {
        const int k = f.axis == s.longAxis ? s.midAxis : s.longAxis;
        from[k] = s.box.m_min[k] + std::clamp(m.num("at"), 0.0, 1.0) * s.side[k];
    }
    // The lobe's direction: the side's outward one, tipped up by `angle` (a head lifting off a reclining mass).
    ON_3dVector dir = f.n;
    const double tip = m.num("angle", 0) * ON_PI / 180;
    if (std::fabs(tip) > 1e-9 && f.axis != 2) dir = std::cos(tip) * f.n + std::sin(tip) * ON_3dVector::ZAxis;
    dir.Unitize();
    // Where the side's own direction leaves the body (the lobe starts there, then tips by `angle`).
    const ON_3dPoint rim = surfaceToward(in, from, f.n, s.maxDim());
    const ON_3dPoint centre = rim + dir * (0.45 * L);
    const int el = ellipsoidAlong(e, centre, dir, L, 0.6 * L, 0.55 * L);
    e.calls.push_back(selectStep({target(), ref(el)}));
    e.calls.push_back(runStep("BooleanUnion"));
    e.summary = "grew a lobe " + num(L) + " long out of the " + f.name;
    return e;
}

// The two points of the shape farthest along `axis` (its far ends), from its mesh.
std::pair<ON_3dPoint, ON_3dPoint> farEnds(const Inside& in, int axis)
{
    ON_3dPoint lo = ON_3dPoint::UnsetPoint, hi = ON_3dPoint::UnsetPoint;
    for (const ON_3dPoint& p : in.v) {
        if (!lo.IsValid() || p[axis] < lo[axis]) lo = p;
        if (!hi.IsValid() || p[axis] > hi[axis]) hi = p;
    }
    return {lo, hi};
}

MoveExpansion bridge(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "bridge needs a closed polysurface", e;
    Inside in(*s.brep);
    const int a = s.axisNamed(m.str("axis"), s.longAxis);
    auto [p, q] = farEnds(in, a);
    if (!p.IsValid() || !q.IsValid()) return e.gap = "bridge found no ends on this shape", e;
    const double r = std::max(m.num("size", 0.32), 0.02) * 0.5 * s.minDim();
    // Into each end a little, so the limb starts inside the body.
    const ON_3dPoint cen = s.box.Center();
    ON_3dVector dp = cen - p, dq = cen - q;
    dp.Unitize(), dq.Unitize();
    const double in1 = 1.2 * r;
    ON_3dPoint a0 = p + dp * in1, b0 = q + dq * in1;
    // Lifted toward the far side of the bend (the limb arches over the opening it makes).
    const double lift = m.num("lift", 0) * s.minDim();
    ON_3dPoint mid = 0.5 * (a0 + b0);
    mid.z += lift;
    if (a0.DistanceTo(b0) < 2 * r) return e.skip = "the ends are already together", e;
    if (std::fabs(lift) > 1e-9) e.calls.push_back(runStep("InterpCrv " + pt(a0) + " " + pt(mid) + " " + pt(b0) + " Enter"));
    else e.calls.push_back(runStep("Line " + pt(a0) + " " + pt(b0)));
    e.calls.push_back(selectStep({ref(1)}));
    e.calls.push_back(runStep("Pipe Round " + num(r) + " " + num(r) + " Enter"));
    e.calls.push_back(selectStep({target(), refAll(3)}));
    e.calls.push_back(runStep("BooleanUnion"));
    e.calls.push_back(selectStep({ref(1)}));
    e.calls.push_back(runStep("Delete"));
    e.summary = "bridged the two ends along " + std::string(axisName(a)) + " with a limb R" + num(r) + ": the form closes into a loop";
    return e;
}

MoveExpansion strings(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "strings need a closed polysurface", e;
    const int a = s.axisNamed(m.str("axis"), s.shortAxis);
    int u = (a + 1) % 3, w = (a + 2) % 3;
    if (s.side[w] > s.side[u]) std::swap(u, w);
    Inside in(*s.brep);
    const ON_3dPoint cen = s.box.Center();
    if (in.inside(cen)) return e.skip = "no opening through the middle to string across (strings follow a hole)", e;
    // The opening's half widths each way across, found by walking out from the middle until inside the body.
    auto reach = [&](const ON_3dVector& d) {
        const int n = 200;
        const double far = 0.5 * s.side[u] + 0.5 * s.side[w];
        for (int i = 1; i <= n; ++i)
            if (in.inside(cen + d * (far * i / n))) return far * i / n;
        return -1.0;
    };
    ON_3dVector U(0, 0, 0), W(0, 0, 0);
    U[u] = 1, W[w] = 1;
    const double ru0 = reach(-U), ru1 = reach(U), rw = std::max(reach(W), reach(-W));
    if (ru0 < 0 || ru1 < 0 || rw < 0) return e.skip = "the opening is not closed round the middle (strings need walls on both sides)", e;
    const int n = std::clamp(int(m.num("count", 7)), 1, 24);
    const double r = std::max(m.num("width", 0.012), 0.002) * s.minDim();
    const double embed = 0.3 * std::min(ru0, ru1) + 2 * r;
    for (int i = 0; i < n; ++i) {
        const double t = n == 1 ? 0 : -1 + 2.0 * i / (n - 1);
        // A fan: spread wide on one side, gathered on the other.
        const ON_3dPoint p0 = cen - U * (ru0 + embed) + W * (0.55 * rw * t);
        const ON_3dPoint p1 = cen + U * (ru1 + embed) + W * (0.18 * rw * t);
        e.calls.push_back(runStep("Line " + pt(p0) + " " + pt(p1)));
    }
    std::vector<Json> lines;
    for (int i = 0; i < n; ++i) lines.push_back(ref(i + 1));
    e.calls.push_back(selectStep(lines));
    e.calls.push_back(runStep("Pipe Round " + num(r) + " " + num(r) + " Enter"));
    e.calls.push_back(selectStep(lines));
    e.calls.push_back(runStep("Delete"));
    e.summary = std::to_string(n) + " strings R" + num(r) + " across the opening, fanning from one wall to the other";
    return e;
}

// Points spread over the shape's surface (farthest-point picks from its mesh), seeded.
std::vector<std::pair<ON_3dPoint, ON_3dVector>> spreadPoints(const ON_Brep& b, int count, int seed, double minUp)
{
    MeshSettings ms;
    ms.maxDeviation = std::max(1e-4, 0.004 * b.BoundingBox().Diagonal().Length());
    ON_Mesh m = closedMesh(b, ms);
    std::vector<std::pair<ON_3dPoint, ON_3dVector>> cand;
    if (!m.HasVertexNormals()) m.ComputeVertexNormals();
    const bool normals = m.HasVertexNormals();
    // The normals out of the body: when the mesh's signed volume is negative its faces (and normals) look inward.
    double vol = 0;
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const ON_3dVector a(m.m_V[f.vi[0]]), b(m.m_V[f.vi[1]]), c(m.m_V[f.vi[2]]);
        vol += a * ON_CrossProduct(b, c);
        if (f.vi[2] != f.vi[3]) vol += a * ON_CrossProduct(c, ON_3dVector(m.m_V[f.vi[3]]));
    }
    const double outward = vol < 0 ? -1.0 : 1.0;
    for (int i = 0; i < m.m_V.Count(); ++i) {
        ON_3dVector n = normals ? outward * ON_3dVector(m.m_N[i]) : ON_3dVector::ZAxis;
        if (n.z < minUp) continue;  // not on the underside
        cand.push_back({ON_3dPoint(m.m_V[i]), n});
    }
    std::vector<std::pair<ON_3dPoint, ON_3dVector>> out;
    if (cand.empty()) return out;
    std::mt19937 rng{unsigned(seed)};
    out.push_back(cand[rng() % cand.size()]);
    std::vector<double> d(cand.size(), 1e300);
    while (int(out.size()) < count) {
        size_t best = 0;
        double far = -1;
        for (size_t i = 0; i < cand.size(); ++i) {
            d[i] = std::min(d[i], cand[i].first.DistanceTo(out.back().first));
            // a little noise so the picks are not a lattice
            const double score = d[i] * (0.85 + 0.3 * double(rng() % 1000) / 1000.0);
            if (score > far) far = score, best = i;
        }
        if (far <= 0) break;
        out.push_back(cand[best]);
    }
    return out;
}

MoveExpansion dent(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "dent needs a closed polysurface", e;
    const int n = std::clamp(int(m.num("count", 9)), 1, 40);
    const double r = std::max(m.num("size", 0.3), 0.02) * s.minDim();
    const double depth = std::clamp(m.num("depth", 0.35), 0.05, 0.9);  // of the dent's radius
    const auto at = spreadPoints(*s.brep, n, int(m.num("seed", 3)), -0.3);
    if (at.empty()) return e.skip = "no surface to press dents into", e;
    int made = 0;
    std::vector<Json> cutterIds;
    for (const auto& [p, nrm] : at) {
        ON_3dVector d = nrm;
        if (!d.Unitize()) continue;
        const ON_3dPoint centre = p + d * (r * (1 - depth));
        // Flattened along the normal: a scallop rather than a bowl.
        cutterIds.push_back(ref(ellipsoidAlong(e, centre, d, 0.9 * r, 1.25 * r, r)));
        ++made;
    }
    const std::vector<Json>& cutters = cutterIds;
    e.calls.push_back(selectStep({target()}));
    e.calls.push_back(runStep("BooleanDifference"));
    e.calls.push_back(selectStep(cutters));
    e.calls.push_back(keyStep("Enter"));
    e.summary = std::to_string(made) + " dents R" + num(r) + " pressed " + num(depth) + " of their radius in, spread over the surface";
    return e;
}

MoveExpansion terrace(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "terrace needs a closed polysurface", e;
    const int n = std::clamp(int(m.num("count", 3)), 1, 12);
    const double step = std::max(m.num("depth", 0.18), 0.01) * s.minDim();
    const double size = std::clamp(m.num("size", 0.8), 0.1, 1.0);
    const double top = s.box.m_max.z;
    const ON_3dPoint cen = s.box.Center();
    // Nested steps going down, each smaller; off centre toward `at` along the long side.
    const double shiftAt = m.get("at") ? m.num("at") - 0.5 : 0.0;
    for (int k = 1; k <= n; ++k) {
        const double f = size * (1.0 - 0.6 * double(k - 1) / std::max(1, n));
        ON_3dPoint lo = cen, hi = cen;
        for (int ax : {0, 1}) {
            lo[ax] = cen[ax] - 0.5 * f * s.side[ax];
            hi[ax] = cen[ax] + 0.5 * f * s.side[ax];
        }
        if (s.longAxis != 2) {
            const double sh = shiftAt * s.side[s.longAxis] * (1 - f);
            lo[s.longAxis] += sh, hi[s.longAxis] += sh;
        }
        lo.z = top - k * step;
        e.calls.push_back(runStep("Box " + num(lo.x) + "," + num(lo.y) + "," + num(lo.z) + " " + num(hi.x) + "," + num(hi.y) + "," + num(lo.z) + " " +
                                  num(k * step + 0.1 * s.minDim())));
    }
    std::vector<Json> cutters;
    for (int i = 0; i < n; ++i) cutters.push_back(ref(i + 1));
    e.calls.push_back(selectStep({target()}));
    e.calls.push_back(runStep("BooleanDifference"));
    e.calls.push_back(selectStep(cutters));
    e.calls.push_back(keyStep("Enter"));
    e.summary = std::to_string(n) + " terraces " + num(step) + " deep each, cut down into the top";
    return e;
}

MoveExpansion segment(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "segment needs a closed polysurface", e;
    const int a = s.axisNamed(m.str("axis"), s.longAxis);
    const int n = std::clamp(int(m.num("count", 5)), 2, 40);  // pieces
    const double gap = std::max(m.num("gap", 0.08), 0.005) * s.minDim();
    std::string said;
    const double r = rhythmRatio(m, 1.0, &said);
    // Piece lengths: even, or each the last over the ratio's n-th root (a 48D rhythm from big to small).
    std::vector<double> len(size_t(n), 1.0);
    for (int i = 1; i < n; ++i) len[size_t(i)] = len[size_t(i - 1)] / std::pow(r, 1.0 / (n - 1));
    double sum = 0;
    for (double l : len) sum += l;
    double t = s.box.m_min[a];
    for (int i = 0; i + 1 < n; ++i) {
        t += s.side[a] * len[size_t(i)] / sum;
        ON_3dPoint lo = s.box.m_min, hi = s.box.m_max;
        for (int k = 0; k < 3; ++k) lo[k] -= 0.05 * s.maxDim(), hi[k] += 0.05 * s.maxDim();
        lo[a] = t - 0.5 * gap, hi[a] = t + 0.5 * gap;
        e.calls.push_back(runStep("Box " + num(lo.x) + "," + num(lo.y) + "," + num(lo.z) + " " + num(hi.x) + "," + num(hi.y) + "," + num(lo.z) + " " +
                                  num(hi.z - lo.z)));
    }
    std::vector<Json> cutters;
    for (int i = 0; i + 1 < n; ++i) cutters.push_back(ref(i + 1));
    e.calls.push_back(selectStep({target()}));
    e.calls.push_back(runStep("BooleanDifference"));
    e.calls.push_back(selectStep(cutters));
    e.calls.push_back(keyStep("Enter"));
    e.summary = std::to_string(n) + " segments along " + std::string(axisName(a)) + ", gaps " + num(gap) + (said.empty() ? "" : ", lengths by " + said);
    return e;
}

MoveExpansion stack(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.geometry) return e.gap = "stack needs a shape", e;
    const int a = s.axisNamed(m.str("axis"), 2);
    const int n = std::clamp(int(m.num("count", 5)), 2, 40);
    const double f = std::clamp(m.num("scale", 1.0), 0.05, 4.0);
    const ON_3dPoint cen = s.box.Center();
    e.calls.push_back(selectStep({target()}));
    if (std::fabs(f - 1) > 1e-6) e.calls.push_back(runStep("Scale " + pt(cen) + " " + num(f)));
    const double unit = s.side[a] * f;
    std::string said;
    // The gap: `gap` times the unit (Judd's: the unit's own height); a rhythm (48D) makes it the unit over the ratio.
    double gap = m.num("gap", 1.0) * unit;
    if (m.get("rhythm")) gap = unit / rhythmRatio(m, 1.0, &said);
    std::string line = "Copy " + pt(cen);
    for (int i = 1; i < n; ++i) {
        ON_3dPoint q = cen;
        q[a] += i * (unit + gap);
        line += " " + pt(q);
    }
    line += " Enter";
    e.calls.push_back(runStep(line));
    e.summary = std::to_string(n) + " units along " + std::string(axisName(a)) + ", gaps " + num(gap) + (said.empty() ? " (equal)" : " (" + said + ")");
    return e;
}

MoveExpansion net(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep) return e.gap = "net needs a polysurface", e;
    const int rings = std::clamp(int(m.num("count", 9)), 2, 60);
    const int loops = std::clamp(int(m.num("loops", 5)), 0, 60);
    const double r = std::max(m.num("width", 0.012), 0.002) * s.minDim();
    const ON_3dPoint cen = s.box.Center();
    const int up = s.axisNamed(m.str("axis"), 2);
    int across = up == s.longAxis ? s.midAxis : s.longAxis;
    if (across == up) across = (up + 1) % 3;
    ON_3dPoint q = cen;
    q[up] += 1;
    // Rings: planes square to `axis` spaced so `count` fall inside; loops: planes square to the long side across it.
    const double sp1 = s.side[up] / (rings + 1);
    ON_3dPoint base1 = cen;
    if (rings % 2 == 0) base1[up] += 0.5 * sp1;
    e.calls.push_back(selectStep({target()}));
    e.calls.push_back(runStep("Contour " + pt(base1) + " " + pt(q) + " " + num(sp1)));
    std::vector<Json> curves = {refAll(2)};
    if (loops > 0) {
        const double sp2 = s.side[across] / (loops + 1);
        ON_3dPoint base2 = cen, q2 = cen;
        if (loops % 2 == 0) base2[across] += 0.5 * sp2;
        q2[across] += 1;
        e.calls.push_back(selectStep({target()}));
        e.calls.push_back(runStep("Contour " + pt(base2) + " " + pt(q2) + " " + num(sp2)));
        curves.push_back(refAll(4));
    }
    // The sections rebuilt light first (a contour of a curved body carries hundreds of control points; the pipe then
    // carries them round its section).
    e.calls.push_back(selectStep(curves));
    e.calls.push_back(runStep("Rebuild 16 Enter"));
    e.calls.push_back(selectStep(curves));
    e.calls.push_back(runStep("Pipe Round " + num(r) + " Enter"));
    std::vector<Json> gone = curves;
    gone.insert(gone.begin(), target());
    e.calls.push_back(selectStep(gone));
    e.calls.push_back(runStep("Delete"));
    e.summary = "the shape drawn as lines: " + std::to_string(rings) + " rings across " + axisName(up) + (loops ? " and " + std::to_string(loops) + " loops across " + axisName(across) : "") +
                ", piped R" + num(r) + ", the solid taken away";
    return e;
}

// ---- the translators: made in core

// Closed outer section curves of `b` in `plane` (inner loops, holes, left out).
std::vector<std::unique_ptr<ON_Curve>> outerSections(const ON_Brep& b, const ON_Plane& plane, double tol)
{
    PlaneCut cut = cutWithPlane({&b}, plane, tol);
    std::vector<std::unique_ptr<ON_Curve>> closed;
    for (auto& cv : cut.curves)
        if (cv && cv->IsClosed()) closed.push_back(std::move(cv));
    std::vector<ON_BoundingBox> boxes;
    for (auto& cv : closed) boxes.push_back(cv->BoundingBox());
    std::vector<std::unique_ptr<ON_Curve>> out;
    for (size_t i = 0; i < closed.size(); ++i) {
        bool inner = false;
        for (size_t j = 0; j < closed.size() && !inner; ++j)
            if (i != j && boxes[j].Includes(boxes[i]) && boxes[j].Diagonal().Length() > boxes[i].Diagonal().Length() * 1.0001) inner = true;
        if (!inner) out.push_back(std::move(closed[i]));
    }
    return out;
}

MoveExpansion sliceStack(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep || !s.brep->IsSolid()) return e.gap = "slice_stack needs a closed polysurface", e;
    const int a = s.axisNamed(m.str("axis"), s.longAxis);
    int u = (a + 1) % 3, v = (a + 2) % 3;
    if (s.side[v] > s.side[u]) std::swap(u, v);
    const int n = std::clamp(int(m.num("count", 14)), 2, 64);
    const double turn = m.num("angle", 40);
    const double swell = m.num("swell", 0.2);
    const double morph = m.num("morph", 0.0);
    const double shift = m.num("shift", 0.0) * s.minDim();
    const double gap = std::clamp(m.num("gap", 0.0), 0.0, 0.8);
    const bool smooth = flag(m, "smooth", false);
    std::string said;
    const double r = rhythmRatio(m, 1.0, &said);
    // Slab thicknesses: even, or shrinking from the foot by the ratio over the whole stack (48D).
    std::vector<double> h(size_t(n), 1.0);
    for (int i = 1; i < n; ++i) h[size_t(i)] = h[size_t(i - 1)] / std::pow(r, 1.0 / (n - 1));
    double sum = 0;
    for (double x : h) sum += x;
    for (double& x : h) x *= s.side[a] / sum;
    const ON_3dPoint cen = s.box.Center();
    ON_3dVector A(0, 0, 0), U(0, 0, 0), V(0, 0, 0);
    A[a] = 1, U[u] = 1, V[v] = 1;
    std::vector<std::unique_ptr<ON_Brep>> slabs;
    std::vector<std::unique_ptr<ON_Curve>> sections;
    bool oneEach = true;
    double z = s.box.m_min[a];
    int empty = 0;
    for (int i = 0; i < n; ++i) {
        if (interrupted()) return e.gap = "slice_stack ran out of time", e;
        const double hi = h[size_t(i)];
        const double t = n == 1 ? 0 : double(i) / (n - 1);
        ON_3dPoint o = cen;
        o[a] = z + 0.5 * hi;
        const ON_Plane plane(o, U, V);
        auto cuts = outerSections(*s.brep, plane, c.tol);
        if (cuts.empty()) {
            ++empty;
            z += hi;
            continue;
        }
        if (cuts.size() != 1) oneEach = false;
        // In the plane: swelled (and its proportion changed by `morph`), turned about the axis, shifted sideways.
        const double sw = 1 + swell * std::sin(ON_PI * t);
        const double su = std::max(0.05, sw * (1 + morph * (t - 0.5))), sv = std::max(0.05, sw * (1 - morph * (t - 0.5)));
        ON_3dPoint axisAt = cen;
        axisAt[a] = o[a];
        ON_Xform xs = ON_Xform::ScaleTransformation(ON_Plane(axisAt, U, V), su, sv, 1);
        ON_Xform xr;
        xr.Rotation(turn * t * ON_PI / 180, A, axisAt);
        ON_Xform xt = ON_Xform::TranslationTransformation(U * (shift * std::sin(ON_PI * t)));
        const ON_Xform all = xt * xr * xs;
        for (auto& cv : cuts) {
            cv->Transform(all);
            if (smooth) {
                sections.push_back(std::move(cv));
                continue;
            }
            // The slab: from its foot plane up its thickness (less the gap).
            std::unique_ptr<ON_Curve> foot(cv->DuplicateCurve());
            foot->Translate(A * (-0.5 * hi));
            std::string why;
            auto slab = extrudeCurveTapered(*foot, A * (hi * (1 - gap)), 0, false, true, c.tol, why);
            if (slab) slabs.push_back(std::move(slab));
        }
        z += hi;
    }
    std::string how = std::to_string(n) + " slices across " + std::string(axisName(a)) + ", turned " + num(turn) + " degrees over the stack, swelled " +
                      num(swell) + (morph != 0 ? ", profile changing by " + num(morph) : "") + (shift != 0 ? ", swaying " + num(shift) : "") +
                      (said.empty() ? "" : ", thicknesses by " + said);
    if (smooth) {
        if (!oneEach || sections.size() < 2) {
            e.notes.push_back("smooth needs one section at every level: made as slabs instead");
        } else {
            std::vector<const ON_Curve*> secs;
            for (auto& cv : sections) secs.push_back(cv.get());
            dn::flow::FlowLoftOptions lo;
            lo.keepOrder = true;
            auto res = dn::flow::flowLoft(secs, lo, c.tol);
            if (res.brep) {
                e.built = std::shared_ptr<const ON_Geometry>(std::move(res.brep));
                e.summary = how + ", skinned as one smooth face (59B FlowLoft)";
                return e;
            }
            return e.gap = "slice_stack smooth: the loft through the turned sections failed (" + res.error + ")", e;
        }
    }
    if (slabs.empty()) return e.gap = "slice_stack found no closed sections", e;
    if (empty) e.notes.push_back(std::to_string(empty) + " levels cut nothing (left out)");
    e.built = together(slabs);
    e.summary = how + ": " + std::to_string(slabs.size()) + " slabs";
    return e;
}

// The shape's own sections along axis `a`, for `body`: at each of kOwnStations places the outer sections' half extents
// across (u, v) and their middle. `follows` is false when there is nothing to follow: the shape is no closed polysurface,
// too few stations cut it, or it is a prism (every section alike and in line: a box, a cylinder along its axis), which
// its box already describes.
constexpr int kOwnStations = 25;
struct OwnSections {
    bool follows = false;
    std::vector<double> t, hu, hv, cu, cv;
    double maxU = 0, maxV = 0;
    // Linear between the stations, the first and last held to the ends.
    double at(const std::vector<double>& y, double x) const
    {
        if (x <= t.front()) return y.front();
        if (x >= t.back()) return y.back();
        const size_t i = size_t(std::upper_bound(t.begin(), t.end(), x) - t.begin());
        const double w = (x - t[i - 1]) / std::max(t[i] - t[i - 1], 1e-12);
        return y[i - 1] + (y[i] - y[i - 1]) * w;
    }
};

OwnSections ownSections(const MoveShape& s, int a, int u, int v)
{
    OwnSections p;
    if (!s.brep || !s.brep->IsSolid()) return p;
    const Inside in(*s.brep);
    if (in.t.empty() || interrupted()) return p;
    std::vector<double> ts, at;
    for (int i = 0; i < kOwnStations; ++i) {
        const double t = 0.5 - 0.5 * std::cos(ON_PI * (double(i) + 0.5) / double(kOwnStations));  // denser at the ends, none on them
        ts.push_back(t), at.push_back(s.box.m_min[a] + t * s.side[a]);
    }
    const auto cuts = cutsOf(in, a, at, u);
    for (size_t i = 0; i < cuts.size(); ++i) {
        ON_BoundingBox box;
        for (const CutStretch& c : cuts[i]) box.Union(c.box);
        if (!box.IsValid()) continue;
        p.t.push_back(ts[i]);
        p.hu.push_back(0.5 * (box.m_max[u] - box.m_min[u])), p.hv.push_back(0.5 * (box.m_max[v] - box.m_min[v]));
        p.cu.push_back(0.5 * (box.m_max[u] + box.m_min[u])), p.cv.push_back(0.5 * (box.m_max[v] + box.m_min[v]));
    }
    if (p.t.size() < size_t(kOwnStations) * 3 / 5) return OwnSections();
    double minU = 1e300, minV = 1e300, drift = 0;
    for (size_t i = 0; i < p.t.size(); ++i) {
        p.maxU = std::max(p.maxU, p.hu[i]), p.maxV = std::max(p.maxV, p.hv[i]);
        minU = std::min(minU, p.hu[i]), minV = std::min(minV, p.hv[i]);
        drift = std::max({drift, std::fabs(p.cu[i] - p.cu[0]), std::fabs(p.cv[i] - p.cv[0])});
    }
    if (!(p.maxU > 0) || !(p.maxV > 0)) return OwnSections();
    const double same = 1e-3 * std::max(p.maxU, p.maxV);
    p.follows = p.maxU - minU > same || p.maxV - minV > same || drift > same;
    return p;
}

// Card 61F: the shape remade as one smooth lofted body, sized by its box: superellipse sections (`round` 1 an ellipse,
// 0 nearly square) along `axis`, the near end rounded off over `nose` of the length and the far one over `tail`, the far
// end `scale` of the near one, the middle swelling by `swell` (below 0 a waist), the far end lifted by `lift` and swayed
// sideways by `shift` (shares of the smallest side); `flat` flattens the underside and sets it on the ground. `segments`
// (2 or more) makes it of that many plates along its length instead, each a little fuller at its front than at its back
// so it laps over the next (`gap` > 0: apart): shingled armour. Every section is a non-rational periodic curve, so the body
// takes Taper, Bend, Twist and ScaleNU afterwards (a filleted box does not) and Booleans cut it as any solid.
MoveExpansion body(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.box.IsValid()) return e.gap = "body needs a shape with a size", e;
    const int a = s.axisNamed(m.str("axis"), s.longAxis);
    int u = (a + 1) % 3, v = (a + 2) % 3;
    // v the vertical one when the axis lies flat (the underside is v's low side), else the shorter one.
    if (a != 2) u = 3 - a - 2, v = 2;
    else if (s.side[v] > s.side[u]) std::swap(u, v);
    const int n = std::clamp(int(m.num("count", 17)), 5, 40);
    const double round = std::clamp(m.num("round", 0.7), 0.0, 1.0);
    const double nose = std::clamp(m.num("nose", 0.22), 0.0, 0.5);
    const double tail = std::clamp(m.get("tail") ? m.num("tail") : nose, 0.0, 0.5);
    const double scale = std::clamp(m.num("scale", 1.0), 0.05, 4.0);
    const double swell = std::clamp(m.num("swell", 0.0), -0.8, 2.0);
    const double flat = v == 2 ? std::clamp(m.num("flat", 0.0), 0.0, 1.0) : 0.0;
    const double lift = m.num("lift", 0.0) * s.minDim(), shift = m.num("shift", 0.0) * s.minDim();
    const int segments = std::clamp(int(m.num("segments", 1)), 1, 16);
    const double lap = 0.09, gapShare = std::clamp(m.num("gap", 0.0), 0.0, 0.5) / double(segments);
    const double p = 2 + (1 - round) * 6;  // the superellipse's exponent
    auto endRound = [](double x, double over, double least) {
        if (over <= 1e-6 || x >= over) return 1.0;
        const double q = 1 - x / over;
        return std::max(least, std::sqrt(std::max(0.0, 1 - q * q)));
    };
    // The language's contour along the axis (its taper, its swell, its rounded ends), 1 at its fullest.
    auto contour = [&](double t) {
        const double ends = endRound(t, nose, 0.05) * endRound(1 - t, tail, 0.04);
        return (1 + (scale - 1) * t) * (1 + swell * std::sin(ON_PI * t)) * ends;
    };
    double fmax = 0;
    for (int i = 0; i <= 200; ++i) fmax = std::max(fmax, contour(i / 200.0));
    if (!(fmax > 0)) return e.gap = "body: the profile has no size", e;
    // The shape's own sections, when the move asks for them (`follow` yes) and it has any to follow (a box or a mesh
    // has none): the body keeps each section's middle, so a bent bar stays bent, and each section's size cut down to the
    // language's contour where the shape is fuller than it (a blob's own pointed end is not tapered a second time; a
    // bar's blunt end is rounded off). The language sets the roundness of the sections either way. Not the default:
    // measured on every language through MCP (2026-12-23), a language's own mass made that way on an S-bent bar, which
    // `proportion` had stretched first, came out a thin wavy wall, no longer the language's mass, and slower to mesh
    // and to check; sized by the box it is the language's mass in the shape's place.
    OwnSections own;
    if (lower(m.str("follow")) == "yes") own = ownSections(s, a, u, v);
    if (interrupted()) return e.gap = "body ran out of time", e;
    // The size at t: a share of the box's (no sections followed) or of the shape's own section there.
    auto profile = [&](double t) {
        const double f = contour(t) / fmax;
        if (!own.follows) return f;
        const double r = std::sqrt((own.at(own.hu, t) / own.maxU) * (own.at(own.hv, t) / own.maxV));
        return r > 1e-9 ? std::min(1.0, f / r) : 1.0;
    };
    const ON_3dPoint cen = s.box.Center();
    const double halfU = 0.5 * s.side[u], halfV = 0.5 * s.side[v];
    const int K = 28;
    // The section at t (0..1 along the axis), its size times g.
    auto section = [&](double t, double g) -> std::unique_ptr<ON_Curve> {
        const double k = std::max(0.02, profile(t)) * g;
        double A = halfU * k, Bt = halfV * k;
        ON_3dPoint o = cen;
        if (own.follows) {
            A = std::max(0.02 * own.maxU, own.at(own.hu, t) * profile(t)) * g;
            Bt = std::max(0.02 * own.maxV, own.at(own.hv, t) * profile(t)) * g;
            o[u] = own.at(own.cu, t), o[v] = own.at(own.cv, t);
        }
        const double Bb = Bt * (1 - 0.45 * flat);
        const double pb = p + 8 * flat;
        o[a] = s.box.m_min[a] + t * s.side[a];
        o[u] += shift * t * t;
        o[v] = (flat > 0 ? s.box.m_min[v] + Bb : o[v]) + lift * t * t;
        std::vector<ON_3dPoint> pts;
        for (int j = 0; j < K; ++j) {
            const double th = 2 * ON_PI * (j + 0.5) / K, cs = std::cos(th), sn = std::sin(th);
            const double e2 = sn >= 0 ? 2 / p : 2 / pb;
            ON_3dPoint q = o;
            q[u] += A * (cs >= 0 ? 1 : -1) * std::pow(std::fabs(cs), e2);
            q[v] += (sn >= 0 ? Bt : Bb) * (sn >= 0 ? 1 : -1) * std::pow(std::fabs(sn), e2);
            pts.push_back(q);
        }
        // Periodic uniform cubic through the samples' hull: closed, smooth, non-rational.
        auto cv = std::make_unique<ON_NurbsCurve>();
        if (!cv->CreatePeriodicUniformNurbs(3, 4, K, pts.data())) return nullptr;
        return cv;
    };
    auto loftOf = [&](const std::vector<std::unique_ptr<ON_Curve>>& secs, std::string& why) -> std::unique_ptr<ON_Brep> {
        std::vector<const ON_Curve*> ptrs;
        for (auto& cv : secs) ptrs.push_back(cv.get());
        dn::flow::FlowLoftOptions lo;
        lo.keepOrder = true;
        lo.cap = true;
        auto res = dn::flow::flowLoft(ptrs, lo, c.tol);
        if (!res.brep) {
            why = "the loft through the sections failed (" + res.error + ")";
            return nullptr;
        }
        if (!res.brep->IsSolid()) {
            why = "the lofted body did not close into a solid";
            return nullptr;
        }
        return std::move(res.brep);
    };
    std::vector<std::unique_ptr<ON_Brep>> parts;
    for (int sg = 0; sg < segments; ++sg) {
        if (interrupted()) return e.gap = "body ran out of time", e;
        // One body (cosine-spaced sections, denser at the ends), or a plate from t0 to t1 lapping a little over the next.
        double t0 = 0, t1 = 1;
        int ns = n;
        if (segments > 1) {
            t0 = double(sg) / segments + (sg ? 0.5 * gapShare : 0);
            t1 = std::min(1.0, double(sg + 1) / segments + (sg + 1 < segments ? (gapShare > 0 ? -0.5 * gapShare : 0.02) : 0));
            ns = std::max(5, n / segments + 3);
        }
        std::vector<std::unique_ptr<ON_Curve>> secs;
        for (int i = 0; i < ns; ++i) {
            const double w = segments > 1 ? double(i) / double(ns - 1) : 0.5 - 0.5 * std::cos(ON_PI * double(i) / double(ns - 1));
            const double t = t0 + (t1 - t0) * w;
            const double g = segments > 1 ? 1 + lap * (1 - w) : 1;
            auto cv = section(t, g);
            if (!cv) return e.gap = "body: a section could not be made", e;
            secs.push_back(std::move(cv));
        }
        std::string why;
        auto b = loftOf(secs, why);
        if (!b) return e.gap = "body: " + why, e;
        parts.push_back(std::move(b));
    }
    if (segments > 1) e.built = together(parts);
    else e.built = std::shared_ptr<const ON_Geometry>(std::move(parts.front()));
    e.summary = (segments > 1 ? std::to_string(segments) + " lapped plates" : std::string("one smooth lofted body")) + " along " + axisName(a) + ", round " +
                num(round) + ", nose " + num(nose) + ", tail " + num(tail) + (scale != 1 ? ", far end " + num(scale) : "") +
                (swell != 0 ? ", swell " + num(swell) : "") + (flat > 0 ? ", flat underside " + num(flat) : "") + (lift != 0 ? ", lifted " + num(lift) : "") +
                (shift != 0 ? ", swayed " + num(shift) : "") + (own.follows ? ", following the shape's own sections" : ", sized by the shape's box");
    return e;
}

// A plan curve through the footprint along its long horizontal side: an arc (bend), an S (waves 2), or a folded line.
std::vector<ON_3dPoint> planLine(const MoveShape& s, double bend, int waves, int folds, double offset, int samples)
{
    const int L = s.side[0] >= s.side[1] ? 0 : 1, W = 1 - L;
    std::vector<ON_3dPoint> out;
    const ON_3dPoint cen = s.box.Center();
    const double len = s.side[L], amp = bend * std::max(s.side[W], 0.25 * len);
    const int n = folds > 0 ? folds + 1 : samples;
    for (int i = 0; i <= n; ++i) {
        const double t = double(i) / n;
        ON_3dPoint p = cen;
        p.z = s.box.m_min.z;
        p[L] = s.box.m_min[L] + t * len;
        double y;
        if (folds > 0) y = (i % 2 == 0 ? -0.5 : 0.5) * amp;           // a zigzag: alternate sides at each fold
        else if (waves <= 1) y = amp * (1 - std::pow(2 * t - 1, 2)) - 0.5 * amp;  // an arc
        else y = 0.5 * amp * std::sin(waves * ON_PI * t);             // an S
        p[W] += y + offset;
        out.push_back(p);
    }
    return out;
}

// A closed outline of a band `thick` wide round the plan line (smooth: cubic sides; folded: straight sides, mitred).
std::unique_ptr<ON_Curve> bandOutline(const std::vector<ON_3dPoint>& line, double thick, bool smooth)
{
    const size_t n = line.size();
    if (n < 2) return nullptr;
    std::vector<ON_3dPoint> left, right;
    for (size_t i = 0; i < n; ++i) {
        ON_3dVector d;
        if (i == 0) d = line[1] - line[0];
        else if (i + 1 == n) d = line[n - 1] - line[n - 2];
        else if (smooth) d = line[i + 1] - line[i - 1];
        else {
            // a mitre: the bisector of the two segments, lengthened so the walls stay `thick` apart
            ON_3dVector d0 = line[i] - line[i - 1], d1 = line[i + 1] - line[i];
            d0.Unitize(), d1.Unitize();
            d = d0 + d1;
            ON_3dVector nrm(-d.y, d.x, 0);
            nrm.Unitize();
            ON_3dVector n0(-d0.y, d0.x, 0);
            const double k = std::max(0.2, nrm * n0);
            left.push_back(line[i] + nrm * (0.5 * thick / k));
            right.push_back(line[i] - nrm * (0.5 * thick / k));
            continue;
        }
        d.z = 0;
        d.Unitize();
        const ON_3dVector nrm(-d.y, d.x, 0);
        left.push_back(line[i] + nrm * (0.5 * thick));
        right.push_back(line[i] - nrm * (0.5 * thick));
    }
    auto pc = std::make_unique<ON_PolyCurve>();
    auto side = [&](const std::vector<ON_3dPoint>& p) -> ON_Curve* {
        if (smooth) {
            std::vector<double> t;
            for (size_t i = 0; i < p.size(); ++i) t.push_back(double(i) / (p.size() - 1));
            auto cv = dn::flow::interpolateCubic(p, t);
            return cv ? cv.release() : nullptr;
        }
        ON_Polyline pl;
        for (const auto& q : p) pl.Append(q);
        return new ON_PolylineCurve(pl);
    };
    std::vector<ON_3dPoint> rr(right.rbegin(), right.rend());
    ON_Curve* a = side(left);
    ON_Curve* b = side(rr);
    if (!a || !b) {
        delete a;
        delete b;
        return nullptr;
    }
    pc->Append(a);
    pc->Append(new ON_LineCurve(left.back(), rr.front()));
    pc->Append(b);
    pc->Append(new ON_LineCurve(rr.back(), left.front()));
    return pc;
}

MoveExpansion band(const MoveContext& c, bool folded)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.geometry) return e.gap = "a band needs a shape", e;
    const int count = std::clamp(int(m.num("count", 1)), 1, 6);
    const int folds = folded ? std::clamp(int(m.num("folds", 3)), 1, 12) : 0;
    const double bend = m.num("bend", folded ? 0.5 : 0.6);
    const int waves = int(m.num("waves", 1));
    const int L = s.side[0] >= s.side[1] ? 0 : 1;
    // Height: the shape's own, or `height` times the band's length when that is taller (a wall one walks beside).
    const double H = std::max(s.side[2], m.num("height", 0.0) * s.side[L]);
    const double thick = std::max(m.num("size", 0.03), 0.003) * H;
    const double lean = m.num("angle", 0.0);
    const double spacing = m.num("gap", 0.8) * std::max(s.side[1 - L], 0.2 * s.side[L]);
    std::vector<std::unique_ptr<ON_Brep>> parts;
    for (int k = 0; k < count; ++k) {
        if (interrupted()) return e.gap = "band ran out of time", e;
        const double off = (k - 0.5 * (count - 1)) * spacing;
        const double b = (k % 2 == 0 ? 1 : -1) * bend;  // neighbours curve the other way: the walk between them narrows and opens
        auto line = planLine(s, b, waves, folds, off, 24);
        auto outline = bandOutline(line, thick, folds == 0);
        if (!outline) return e.gap = "the band's outline could not be made", e;
        std::string why;
        auto solid = extrudeCurveTapered(*outline, ON_3dVector(0, 0, H), 0, false, true, c.tol, why);
        if (!solid) return e.gap = "the band could not be made (" + why + ")", e;
        if (std::fabs(lean) > 1e-9) {
            // Tipped over its own chord at the foot, alternating sides.
            const ON_3dPoint p0 = line.front(), p1 = line.back();
            ON_Xform xr;
            xr.Rotation((k % 2 == 0 ? 1 : -1) * lean * ON_PI / 180, p1 - p0, p0);
            solid->Transform(xr);
        }
        parts.push_back(std::move(solid));
    }
    e.built = together(parts);
    e.summary = std::to_string(count) + (folded ? " folded plate" : " standing band") + (count > 1 ? "s" : "") + " " + num(H) + " high, " + num(thick) + " thick" +
                (folded ? ", " + std::to_string(folds) + " folds" : ", bent " + num(bend)) + (lean != 0 ? ", leaning " + num(lean) + " degrees" : "") +
                " (developable: straight up every line)";
    return e;
}

struct Grid {
    int n[3] = {1, 1, 1};
    double cell[3] = {1, 1, 1};
    ON_3dPoint lo;
    std::vector<char> in;
    int at(int i, int j, int k) const { return (k * n[1] + j) * n[0] + i; }
    bool has(int i, int j, int k) const { return i >= 0 && j >= 0 && k >= 0 && i < n[0] && j < n[1] && k < n[2] && in[size_t(at(i, j, k))]; }
    ON_3dPoint corner(int i, int j, int k) const { return ON_3dPoint(lo.x + i * cell[0], lo.y + j * cell[1], lo.z + k * cell[2]); }
};

// Cells whose middle lies in the shape, `cell` the side (grown until there are at most `most` cells).
bool fillGrid(const MoveShape& s, double cell, int most, Grid& g, std::string& why)
{
    if (!s.brep || !s.brep->IsSolid()) return why = "needs a closed polysurface", false;
    for (int tries = 0; tries < 12; ++tries) {
        size_t total = 1;
        for (int k = 0; k < 3; ++k) {
            g.n[k] = std::max(1, int(std::lround(s.side[k] / cell)));
            g.cell[k] = s.side[k] / g.n[k];
            total *= size_t(g.n[k]);
        }
        if (total <= size_t(most)) break;
        cell *= 1.25;
    }
    g.lo = s.box.m_min;
    Inside in(*s.brep);
    g.in.assign(size_t(g.n[0] * g.n[1] * g.n[2]), 0);
    int count = 0;
    for (int k = 0; k < g.n[2]; ++k)
        for (int j = 0; j < g.n[1]; ++j)
            for (int i = 0; i < g.n[0]; ++i) {
                if (interrupted()) return why = "ran out of time", false;
                const ON_3dPoint p(g.lo.x + (i + 0.5) * g.cell[0], g.lo.y + (j + 0.5) * g.cell[1], g.lo.z + (k + 0.5) * g.cell[2]);
                if (in.inside(p)) g.in[size_t(g.at(i, j, k))] = 1, ++count;
            }
    if (!count) return why = "no cell's middle lies inside the shape (cells too big for it)", false;
    return true;
}

MoveExpansion voxelize(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    Grid g;
    std::string why;
    if (!fillGrid(s, std::max(m.num("size", 0.22), 0.02) * s.minDim(), 1500, g, why)) return e.gap = "voxelize " + why, e;
    // Blocks: cells merged greedily into the biggest boxes (along the main axis first, then across), so the body reads
    // as a few large blocks at its core and small ones at its edges. `most` caps a block's run in cells.
    const int most = std::max(1, int(m.num("count", 4)));
    const double inset = std::clamp(m.num("gap", 0.03), 0.0, 0.3);
    std::vector<char> used(g.in.size(), 0);
    std::vector<std::unique_ptr<ON_Brep>> blocks;
    std::map<int, int> sizes;
    const int order[3] = {s.longAxis, s.midAxis, s.shortAxis};
    for (int k = 0; k < g.n[2]; ++k)
        for (int j = 0; j < g.n[1]; ++j)
            for (int i = 0; i < g.n[0]; ++i) {
                const int idx = g.at(i, j, k);
                if (!g.in[size_t(idx)] || used[size_t(idx)]) continue;
                int lo[3] = {i, j, k}, ext[3] = {1, 1, 1};
                auto free = [&](int x0, int x1, int y0, int y1, int z0, int z1) {
                    for (int z = z0; z < z1; ++z)
                        for (int y = y0; y < y1; ++y)
                            for (int x = x0; x < x1; ++x)
                                if (!g.has(x, y, z) || used[size_t(g.at(x, y, z))]) return false;
                    return true;
                };
                for (int ax : order) {
                    while (ext[ax] < most) {
                        int a0[3] = {lo[0], lo[1], lo[2]}, a1[3] = {lo[0] + ext[0], lo[1] + ext[1], lo[2] + ext[2]};
                        a0[ax] = lo[ax] + ext[ax];
                        a1[ax] = a0[ax] + 1;
                        if (!free(a0[0], a1[0], a0[1], a1[1], a0[2], a1[2])) break;
                        ++ext[ax];
                    }
                }
                for (int z = lo[2]; z < lo[2] + ext[2]; ++z)
                    for (int y = lo[1]; y < lo[1] + ext[1]; ++y)
                        for (int x = lo[0]; x < lo[0] + ext[0]; ++x) used[size_t(g.at(x, y, z))] = 1;
                const double cmin = std::min({g.cell[0], g.cell[1], g.cell[2]});
                ON_3dPoint p0 = g.corner(lo[0], lo[1], lo[2]), p1 = g.corner(lo[0] + ext[0], lo[1] + ext[1], lo[2] + ext[2]);
                for (int q = 0; q < 3; ++q) p0[q] += 0.5 * inset * cmin, p1[q] -= 0.5 * inset * cmin;
                if (auto b = axisBox(p0, p1)) blocks.push_back(std::move(b));
                ++sizes[ext[0] * ext[1] * ext[2]];
            }
    if (blocks.empty()) return e.gap = "voxelize made no blocks", e;
    e.built = together(blocks);
    e.summary = std::to_string(blocks.size()) + " blocks from " + std::to_string(int(std::count(g.in.begin(), g.in.end(), 1))) + " cells of " + num(g.cell[0]) + " x " +
                num(g.cell[1]) + " x " + num(g.cell[2]) + " (" + std::to_string(sizes.size()) + " block sizes)";
    return e;
}

MoveExpansion lattice(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    Grid g;
    std::string why;
    if (!fillGrid(s, std::max(m.num("size", 0.5), 0.05) * s.minDim(), 400, g, why)) return e.gap = "lattice " + why, e;
    const double cmin = std::min({g.cell[0], g.cell[1], g.cell[2]});
    const double bar = std::clamp(m.num("width", 0.1), 0.02, 0.45) * cmin;
    // Bars on every edge of a present cell, merged into straight runs (one box a run).
    std::vector<std::unique_ptr<ON_Brep>> bars;
    for (int ax = 0; ax < 3; ++ax) {
        const int p = (ax + 1) % 3, q = (ax + 2) % 3;
        int lim[3] = {g.n[0], g.n[1], g.n[2]};
        // Edge lines along ax at grid nodes (a, b) in p, q: a cell (.., a-1|a, b-1|b) present along the run.
        for (int a = 0; a <= lim[p]; ++a)
            for (int b = 0; b <= lim[q]; ++b) {
                int start = -1;
                for (int t = 0; t <= lim[ax]; ++t) {
                    bool on = false;
                    if (t < lim[ax])
                        for (int da : {-1, 0})
                            for (int db : {-1, 0}) {
                                int ijk[3];
                                ijk[ax] = t, ijk[p] = a + da, ijk[q] = b + db;
                                if (g.has(ijk[0], ijk[1], ijk[2])) on = true;
                            }
                    if (on && start < 0) start = t;
                    if (!on && start >= 0) {
                        int i0[3], i1[3];
                        i0[ax] = start, i0[p] = a, i0[q] = b;
                        i1[ax] = t, i1[p] = a, i1[q] = b;
                        ON_3dPoint p0 = g.corner(i0[0], i0[1], i0[2]), p1 = g.corner(i1[0], i1[1], i1[2]);
                        for (int k : {p, q}) p0[k] -= 0.5 * bar, p1[k] += 0.5 * bar;
                        p0[ax] -= 0.5 * bar, p1[ax] += 0.5 * bar;
                        if (auto bx = axisBox(p0, p1)) bars.push_back(std::move(bx));
                        start = -1;
                    }
                }
            }
    }
    if (bars.empty()) return e.gap = "lattice made no bars", e;
    const int cells = int(std::count(g.in.begin(), g.in.end(), 1));
    // Welded: the grid's box (grown by half a bar) less a square prism through every row of cells along each axis (the
    // cells' insides, inset by half a bar) and less the cells that are not there: one solid, the bars joined at the
    // nodes. When that cannot be made, the bars are kept as touching pieces.
    if (flag(m, "weld", true)) {
        const double hb = 0.5 * bar, far = 2 * bar;
        ON_3dPoint glo = g.lo, ghi = g.corner(g.n[0], g.n[1], g.n[2]);
        for (int k = 0; k < 3; ++k) glo[k] -= hb, ghi[k] += hb;
        std::vector<std::unique_ptr<ON_Brep>> cutters;
        for (int ax = 0; ax < 3; ++ax) {
            const int p = (ax + 1) % 3, q = (ax + 2) % 3;
            for (int a = 0; a < g.n[p]; ++a)
                for (int b = 0; b < g.n[q]; ++b) {
                    bool any = false;
                    for (int t = 0; t < g.n[ax] && !any; ++t) {
                        int ijk[3];
                        ijk[ax] = t, ijk[p] = a, ijk[q] = b;
                        any = g.has(ijk[0], ijk[1], ijk[2]);
                    }
                    if (!any) continue;
                    int i0[3], i1[3];
                    i0[ax] = 0, i0[p] = a, i0[q] = b;
                    i1[ax] = g.n[ax], i1[p] = a + 1, i1[q] = b + 1;
                    ON_3dPoint p0 = g.corner(i0[0], i0[1], i0[2]), p1 = g.corner(i1[0], i1[1], i1[2]);
                    // Each family's second side a hair narrower, so no two cutters lie in one plane (the Boolean cannot join
                    // faces lying on each other): a step of 4 % of half a bar inside the nodes, not seen.
                    p0[p] += hb, p1[p] -= hb, p0[q] += 1.04 * hb, p1[q] -= 1.04 * hb;
                    p0[ax] -= far, p1[ax] += far;
                    if (auto bx = axisBox(p0, p1)) cutters.push_back(std::move(bx));
                }
        }
        for (int k = 0; k < g.n[2]; ++k)
            for (int j = 0; j < g.n[1]; ++j)
                for (int i = 0; i < g.n[0]; ++i) {
                    if (g.has(i, j, k)) continue;
                    ON_3dPoint p0 = g.corner(i, j, k), p1 = g.corner(i + 1, j + 1, k + 1);
                    const int idx[3] = {i, j, k};
                    for (int a = 0; a < 3; ++a) {
                        if (idx[a] == 0) p0[a] -= far;
                        if (idx[a] == g.n[a] - 1) p1[a] += far;
                    }
                    if (auto bx = axisBox(p0, p1)) cutters.push_back(std::move(bx));
                }
        auto whole = axisBox(glo, ghi);
        std::vector<const ON_Brep*> cut;
        for (auto& x : cutters) cut.push_back(x.get());
        BooleanResult r;
        if (whole) r = booleanSets({whole.get()}, cut, BooleanOp::Difference, c.tol);
        if (r.error.empty() && !r.breps.empty()) {
            e.built = together(r.breps);
        } else {
            e.notes.push_back("the lattice could not be made one solid (" + (r.error.empty() ? std::string("no result") : r.error) + "): bars kept as touching pieces");
            e.built = together(bars);
        }
    } else {
        e.built = together(bars);
    }
    e.summary = "an open lattice of " + std::to_string(cells) + " cells " + num(g.cell[0]) + " x " + num(g.cell[1]) + " x " + num(g.cell[2]) + ", bars " + num(bar) +
                " square (" + std::to_string(bars.size()) + " straight runs)";
    return e;
}

MoveExpansion plates(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.geometry) return e.gap = "plates need a shape", e;
    const int n = std::clamp(int(m.num("count", 5)), 2, 9);
    std::mt19937 rng{unsigned(m.num("seed", 7))};
    auto rnd = [&](double lo, double hi) { return lo + (hi - lo) * double(rng() % 10000) / 10000.0; };
    const int L = s.side[0] >= s.side[1] ? 0 : 1, W = 1 - L;
    const double len = s.side[L], wid = std::max(s.side[W], 0.3 * len), hgt = std::max(s.side[2], 0.45 * len);
    const double t = std::max(m.num("size", 0.03), 0.005) * len;
    const ON_3dPoint o(s.box.m_min.x, s.box.m_min.y, s.box.m_min.z);
    ON_3dVector UL(0, 0, 0), UW(0, 0, 0);
    UL[L] = 1, UW[W] = 1;
    const ON_3dVector Z = ON_3dVector::ZAxis;
    std::vector<std::unique_ptr<ON_Brep>> parts;
    std::vector<std::string> said;
    // The rules (in turn, then repeating with new draws): a plate lying on the ground under part of the box; a plate
    // standing along the long side; one leaning across it; a beam rising on a diagonal through them; a small upright
    // plate turned square to the rest. Each overlaps what is there so they weld into one.
    for (int i = 0; i < n; ++i) {
        const int rule = i % 5;
        std::unique_ptr<ON_Brep> b;
        if (rule == 0) {
            // (one random number a variable: which part of a sum or a call is worked out first differs between systems)
            const double l0 = rnd(0.0, 0.15), w0 = rnd(0.05, 0.2), l1 = rnd(0.55, 0.8), w1 = rnd(0.5, 0.75);
            b = boxBrep(o + UL * (len * l0) + UW * (wid * w0), UL * (len * l1), UW * (wid * w1), Z * t);
            said.push_back("lying");
        } else if (rule == 1) {
            const double l0 = rnd(0.2, 0.35), w0 = rnd(0.35, 0.55), l1 = rnd(0.45, 0.65), h1 = rnd(0.55, 0.8);
            b = boxBrep(o + UL * (len * l0) + UW * (wid * w0), UL * (len * l1), UW * t, Z * (hgt * h1));
            said.push_back("standing");
        } else if (rule == 2) {
            const double ang = rnd(28, 40) * ON_PI / 180;
            const double l0 = rnd(0.0, 0.15), w0 = rnd(0.15, 0.3), l1 = rnd(0.35, 0.5), h1 = rnd(0.6, 0.85);
            const ON_3dPoint p = o + UL * (len * l0) + UW * (wid * w0);
            const ON_3dVector up = std::cos(ang) * Z + std::sin(ang) * UW;
            b = boxBrep(p, UL * (len * l1), up * (hgt * h1), ON_CrossProduct(UL, up) * t);
            said.push_back("leaning");
        } else if (rule == 3) {
            const ON_3dPoint p = o + UL * (len * rnd(0.05, 0.2)) + UW * (wid * 0.45);
            const double l1 = rnd(0.75, 0.95), h1 = rnd(0.7, 0.95), w1 = rnd(-0.2, 0.2);
            ON_3dVector dir = UL * (len * l1) + Z * (hgt * h1) + UW * (wid * w1);
            ON_3dVector side = ON_CrossProduct(dir, Z);
            side.Unitize();
            ON_3dVector up = ON_CrossProduct(side, dir);
            up.Unitize();
            b = boxBrep(p - side * (0.9 * t) - up * (0.9 * t), dir, side * (1.8 * t), up * (1.8 * t));
            said.push_back("beam");
        } else {
            const double l0 = rnd(0.6, 0.8), w0 = rnd(0.1, 0.3), w1 = rnd(0.4, 0.65), h1 = rnd(0.3, 0.5);
            b = boxBrep(o + UL * (len * l0) + UW * (wid * w0), UL * t, UW * (wid * w1), Z * (hgt * h1));
            said.push_back("upright");
        }
        if (b) parts.push_back(std::move(b));
    }
    if (parts.empty()) return e.gap = "plates made nothing", e;
    e.built = flag(m, "weld", true) ? welded(parts, c.tol, e.notes) : together(parts);
    std::string list;
    for (size_t i = 0; i < said.size(); ++i) list += (i ? ", " : "") + said[i];
    e.summary = std::to_string(parts.size()) + " plates " + num(t) + " thick placed by rules over the shape's box (" + list + ")" +
                (flag(m, "weld", true) ? ", welded" : "");
    return e;
}

MoveExpansion crumpleMove(const MoveContext& c)
{
    MoveExpansion e;
    const Json& m = *c.move;
    const MoveShape& s = c.shape;
    if (!s.brep) return e.gap = "crumple needs a polysurface", e;
    dn::flow::CrumpleOptions o;
    o.amount = std::clamp(m.num("amount", 0.6), 0.0, 1.0);
    o.size = std::max(m.num("size", 0.35), 0.05) * s.minDim();
    o.fold = std::clamp(m.num("fold", 0.4), 0.0, 1.0);
    o.billow = std::clamp(m.num("swell", 0.3), 0.0, 1.0);
    o.direction = m.num("angle", 45);  // the creases' slant: diagonal across each plate
    o.bendLimit = std::max(m.num("bend", 0.004), 0.0005);  // lower: more plates folded on a diagonal than cold bent
    o.seed = int(m.num("seed", 1));
    auto r = dn::flow::crumple(*s.brep, o, c.tol);
    if (!r.error.empty() || r.panels.empty()) return e.gap = "crumple: " + (r.error.empty() ? std::string("no panels") : r.error), e;
    std::vector<std::unique_ptr<ON_Brep>> parts;
    for (auto& p : r.panels)
        if (p.brep) parts.push_back(std::move(p.brep));
    e.built = together(parts);
    e.summary = std::to_string(parts.size()) + " metal plates (" + std::to_string(r.fold) + " folded on a diagonal, " + std::to_string(r.bendable) +
                " cold bent, " + std::to_string(r.flat) + " flat), largest fold " + num(r.maxFold) + " degrees; thin edges (sheets, no thickness)";
    return e;
}

}  // namespace

void addSculptMoves(std::vector<MoveKind>& v)
{
    auto put = [&](const char* op, const char* what, const char* zh, MoveTranslator t, bool many = false) {
        MoveKind k{op, what, zh, true, {}, std::move(t)};
        k.manyPieces = many;
        for (MoveKind& old : v)
            if (old.op == op) {
                old = std::move(k);
                return;
            }
        v.push_back(std::move(k));
    };
    put("stand", "Turns the long side (or `axis`) upright, resting on the same ground (Rotate3D, Move).", "立起来", stand);
    put("lean", "Tips the shape over its long bottom edge by `angle` degrees (Rotate3D).", "倾斜", lean);
    put("carve", "Scoops a hollow into a face (`on`: top, front, back, side, end, largest): `size` of the face across, `depth` a share of the "
                 "smallest side; deep and wide it is a blind void (Ellipsoid, BooleanDifference).",
        "挖凹", carve);
    put("grow", "Grows a lobe out of a face (`on`, default the end), `size` long, tipped up by `angle`, at `at` along the shape (Ellipsoid, "
                "BooleanUnion).",
        "长出", grow);
    put("bridge", "Joins the shape's two far ends (along `axis`) with a limb `size` thick, `lift` arching it up: a bent form closes into a loop, "
                  "inside running into outside (Line or InterpCrv, Pipe, BooleanUnion).",
        "桥接", bridge);
    put("strings", "Stretches `count` taut lines across a through opening in the middle (after hole), fanning from one wall to the other, "
                   "`width` thick (Line, Pipe).",
        "拉弦", strings, true);
    put("dent", "Presses `count` scallops `size` across into the surface, spread over it (seeded), `depth` of their radius in (Ellipsoid "
                "cutters, BooleanDifference).",
        "压凹", dent);
    put("terrace", "Cuts `count` nested steps down into the top, each `depth` deep and smaller, `size` of the top across (Box cutters, "
                   "BooleanDifference).",
        "台地", terrace);
    put("segment", "Cuts the shape across its long side (or `axis`) into `count` pieces with `gap`s; lengths even or by a `rhythm` (48D); "
                   "works on a thick curve too (Box cutters, BooleanDifference).",
        "分段", segment, true);
    put("stack", "Repeats the shape `count` times along `axis` (z by default), first scaled by `scale`, with gaps `gap` times the unit (1: "
                 "the unit's own size) or by a `rhythm` (Copy).",
        "堆叠", stack, true);
    put("net", "Draws the shape as lines: `count` rings across `axis` (z) and `loops` across the long side, piped `width` thick; the solid "
               "is taken away (Contour, Pipe).",
        "线网", net, true);
    put("slice_stack", "Cuts the shape into `count` slices across `axis` (the long side) and stacks them as slabs, each turned a little more "
                       "(`angle` over the stack), swelled (`swell`), its profile stretched (`morph`) and swayed (`shift`); `gap` between "
                       "slabs, thicknesses even or by a `rhythm` (48D); `smooth`: one lofted face through the turned sections instead (59B "
                       "FlowLoft). Made in core.",
        "切片堆叠", sliceStack);
    put("body", "Remakes the shape as one smooth lofted body: superellipse sections (`round` 1 an ellipse, 0 nearly square) along "
                "`axis`, sized by the shape's box (`follow` yes: each the size and at the middle of the shape's own section there "
                "instead, so a bent bar stays bent and a blob keeps its outline; not on a mesh or a SubD), the near end rounded over "
                "`nose` of the length and the far end over `tail` (following: where the shape's own end is blunter), the far end "
                "`scale` of the near one, `swell` in the "
                "middle (below 0 a waist), the far end lifted by `lift` and swayed by `shift`; `flat` flattens the underside onto the ground; "
                "`segments` makes it of that many plates, each lapping over the next (`gap`: apart). Non-rational, "
                "so later Taper, Bend, Twist and holes work on it. Made in core.",
        "整体光顺的形体", body);
    put("band", "Stands a band `size` x its height thick on a curve through the plan (an arc, or `waves` 2 an S), `height` times its length "
                "at least, `count` bands `gap` apart curving opposite ways, leaning `angle`: developable, straight up every line. Made in core.",
        "钢板弯带", [](const MoveContext& c) { return band(c, false); });
    put("fold_plate", "Stands a plate folded along `folds` vertical lines (a zigzag `bend` wide), otherwise as band. Made in core.", "折板",
        [](const MoveContext& c) { return band(c, true); });
    put("voxelize", "Rebuilds the volume as orthogonal blocks: cells `size` across whose middles lie inside, merged into boxes of up to "
                    "`count` cells a side (big at the core, small at the edges), `gap` between them. Made in core.",
        "体块化", voxelize);
    put("lattice", "Rebuilds the volume as an open lattice: cells `size` across whose middles lie inside, a square bar `width` of a cell on "
                   "every cell edge, welded (weld: false keeps the bars apart). Made in core.",
        "开放格架", lattice);
    put("plates", "Places `count` plates `size` of the length thick over the shape's box by rules (lying, standing, leaning, a diagonal beam, "
                  "an upright), seeded, welded into one. Made in core.",
        "焊接钢板", plates);
    put("crumple", "Skins the shape with metal plates `size` across, folded on a diagonal (`angle` the creases' slant, `bend` the warp a plate "
                   "may be cold bent to: lower folds more), `fold` long creases and `swell` billows (59B's crumple). Sheets, thin edges. "
                   "Made in core.",
        "揉皱金属板", crumpleMove, true);
}

// ---- measures

namespace {

struct Samples {
    double area = 0;
    double developable = 0, concave = 0;
};

// A hollow place on a face: where, and the normal out of the material there.
struct HollowAt {
    ON_3dPoint p;
    ON_3dVector n;
};

// Whether the segment from `from` to `to` meets triangle a b c.
bool segmentMeets(const ON_3dPoint& from, const ON_3dPoint& to, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector d = to - from, e1 = b - a, e2 = c - a;
    const ON_3dVector h = ON_CrossProduct(d, e2);
    const double det = e1 * h;
    if (std::fabs(det) <= 1e-12 * e1.Length() * e2.Length() * d.Length()) return false;
    const ON_3dVector s = from - a;
    const double u = (s * h) / det;
    if (u < 0 || u > 1) return false;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = (d * q) / det;
    if (v < 0 || u + v > 1) return false;
    const double t = (e2 * q) / det;
    return t >= 0 && t <= 1;
}

// The faces that are the wall of a way through (a hole from mouth to mouth), not a dish. The `hollow` faces (bent inward
// nearly all over) joined through shared edges make groups; a group is a way through when its normals look inward all
// the way round (they cancel), they are all square to one direction (its axis), and the line along that axis through the
// group's middle leaves the shape at both ends without meeting it. A blind hole's line meets its floor, a dish's normals
// do not cancel, a trough's look one way: those stay hollows. `at`: each face's hollow samples inside its trims.
std::vector<char> waysThrough(const ON_Brep& b, const std::vector<char>& hollow, const std::vector<std::vector<HollowAt>>& at, double diag)
{
    const int F = b.m_F.Count();
    std::vector<char> through(size_t(F), 0);
    std::vector<int> parent(static_cast<size_t>(F));
    for (int i = 0; i < F; ++i) parent[size_t(i)] = i;
    std::function<int(int)> find = [&](int x) { return parent[size_t(x)] == x ? x : parent[size_t(x)] = find(parent[size_t(x)]); };
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        if (e.m_ti.Count() != 2) continue;
        const int f0 = b.m_T[e.m_ti[0]].FaceIndexOf(), f1 = b.m_T[e.m_ti[1]].FaceIndexOf();
        if (f0 >= 0 && f1 >= 0 && f0 != f1 && hollow[size_t(f0)] && hollow[size_t(f1)]) parent[size_t(find(f0))] = find(f1);
    }
    std::map<int, std::vector<int>> groups;
    for (int i = 0; i < F; ++i)
        if (hollow[size_t(i)]) groups[find(i)].push_back(i);
    std::unique_ptr<ON_Mesh> mesh;
    for (const auto& [root, faces] : groups) {
        ON_3dVector sum(0, 0, 0), where(0, 0, 0);
        double m[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
        int n = 0;
        for (int fi : faces)
            for (const HollowAt& h : at[size_t(fi)]) {
                sum += h.n;
                where += ON_3dVector(h.p);
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c) m[r][c] += h.n[r] * h.n[c];
                ++n;
            }
        if (n < 6 || sum.Length() > 0.25 * n) continue;
        const ON_3dPoint mid = ON_3dPoint(where / double(n));
        // The direction the normals are most nearly square to: the largest of trace x I - M, by repeated multiplying.
        const double tr = m[0][0] + m[1][1] + m[2][2];
        ON_3dVector axis(0, 0, 0);
        double least = 1e300;
        for (int start = 0; start < 3; ++start) {
            ON_3dVector x(start == 0 ? 1.0 : 0.0, start == 1 ? 1.0 : 0.0, start == 2 ? 1.0 : 0.0);
            for (int it = 0; it < 80; ++it) {
                ON_3dVector y;
                for (int r = 0; r < 3; ++r) y[r] = tr * x[r] - (m[r][0] * x[0] + m[r][1] * x[1] + m[r][2] * x[2]);
                if (!y.Unitize()) break;
                x = y;
            }
            double q = 0;
            for (int r = 0; r < 3; ++r) q += x[r] * (m[r][0] * x[0] + m[r][1] * x[1] + m[r][2] * x[2]);
            if (q < least) least = q, axis = x;
        }
        if (!(least < 0.1 * n)) continue;  // no one axis (a ball-shaped hollow)
        if (!mesh) {
            MeshSettings ms;
            ms.maxDeviation = std::max(1e-4, 0.004 * diag);
            mesh = std::make_unique<ON_Mesh>(closedMesh(b, ms));
        }
        const bool dbl = mesh->HasDoublePrecisionVertices();
        auto vertex = [&](int i) { return dbl ? mesh->m_dV[i] : ON_3dPoint(mesh->m_V[i]); };
        bool meets = mesh->m_F.Count() == 0;  // no mesh: not judged
        for (const double side : {-1.0, 1.0}) {
            const ON_3dPoint to = mid + side * 2.0 * diag * axis;
            for (int f = 0; f < mesh->m_F.Count() && !meets; ++f) {
                const ON_MeshFace& mf = mesh->m_F[f];
                meets = segmentMeets(mid, to, vertex(mf.vi[0]), vertex(mf.vi[1]), vertex(mf.vi[2])) ||
                        (mf.vi[3] != mf.vi[2] && segmentMeets(mid, to, vertex(mf.vi[0]), vertex(mf.vi[2]), vertex(mf.vi[3])));
            }
        }
        if (!meets)
            for (int fi : faces) through[size_t(fi)] = 1;
    }
    return through;
}

// Curvature samples over every face (an n x n grid in each face's domain: a rough share is enough). The concave share
// leaves out the walls of ways through (waysThrough): a hole right through is counted by through_holes, not as a dish.
Samples curvatureSamples(const ON_Brep& b, double diag)
{
    Samples out;
    const int F = b.m_F.Count();
    std::vector<double> concaveArea(static_cast<size_t>(F), 0.0);
    std::vector<char> hollow(static_cast<size_t>(F), 0);
    std::vector<std::vector<HollowAt>> at(static_cast<size_t>(F));
    const double kFlat = 1.0 / (4.0 * diag * diag);   // |K| under this: developable (a sphere of radius 2 x the size is "flat")
    const double kTight = 2.0 / std::max(diag, 1e-9);   // concave when it bends inward tighter than half the size
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
        const double area = one ? brepAreaQuick(*one) : 0;
        if (!(area > 0)) continue;
        out.area += area;
        if (f.IsPlanar(nullptr, 1e-6)) {
            out.developable += area;
            continue;
        }
        const ON_Interval du = f.Domain(0), dv = f.Domain(1);
        const int n = 7;
        int dev = 0, con = 0, all = 0;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                const double u = du.ParameterAt((i + 0.5) / n), v = dv.ParameterAt((j + 0.5) / n);
                ON_3dPoint P;
                ON_3dVector Su, Sv, Suu, Suv, Svv;
                if (!f.Ev2Der(u, v, P, Su, Sv, Suu, Suv, Svv)) continue;
                ON_3dVector N = ON_CrossProduct(Su, Sv);
                if (!N.Unitize()) continue;
                if (f.m_bRev) N = -N;
                double gauss = 0, mean = 0, k1 = 0, k2 = 0;
                ON_3dVector K1, K2;
                if (!ON_EvPrincipalCurvatures(Su, Sv, Suu, Suv, Svv, N, &gauss, &mean, &k1, &k2, K1, K2)) continue;
                ++all;
                if (std::fabs(gauss) < kFlat) ++dev;
                // Bending toward the outward normal (a dish seen from outside) more tightly than half the size.
                if (mean > 0 && std::max(k1, k2) > kTight) {
                    ++con;
                    if (insideTrims(f, u, v)) at[size_t(fi)].push_back({P, N});
                }
            }
        if (all) {
            out.developable += area * double(dev) / all;
            concaveArea[size_t(fi)] = area * double(con) / all;
            hollow[size_t(fi)] = 5 * con >= 4 * all;
        }
    }
    const std::vector<char> through = waysThrough(b, hollow, at, diag);
    for (int fi = 0; fi < F; ++fi)
        if (!through[size_t(fi)]) out.concave += concaveArea[size_t(fi)];
    return out;
}

// Each piece (faces joined through shared edges) as its faces.
std::vector<std::vector<int>> piecesOf(const ON_Brep& b)
{
    std::vector<int> parent(size_t(b.m_F.Count()));
    for (size_t i = 0; i < parent.size(); ++i) parent[i] = int(i);
    std::function<int(int)> root = [&](int x) { return parent[size_t(x)] == x ? x : parent[size_t(x)] = root(parent[size_t(x)]); };
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        for (int k = 1; k < e.m_ti.Count(); ++k) {
            const int a = root(b.m_T[e.m_ti[0]].FaceIndexOf()), c = root(b.m_T[e.m_ti[k]].FaceIndexOf());
            if (a >= 0 && c >= 0) parent[size_t(a)] = c;
        }
    }
    std::map<int, std::vector<int>> g;
    for (int f = 0; f < b.m_F.Count(); ++f) g[root(f)].push_back(f);
    std::vector<std::vector<int>> out;
    for (auto& [r, fs] : g) out.push_back(fs);
    return out;
}

// The mesh's vertices (for the twist).
std::vector<ON_3dPoint> meshPoints(const ON_Brep& b)
{
    MeshSettings ms;
    ms.maxDeviation = std::max(1e-4, 0.004 * b.BoundingBox().Diagonal().Length());
    const ON_Mesh m = closedMesh(b, ms);
    std::vector<ON_3dPoint> out;
    for (int i = 0; i < m.m_V.Count(); ++i) out.push_back(ON_3dPoint(m.m_V[i]));
    return out;
}

}  // namespace

std::vector<std::pair<double, double>> stretchesAcross(const ON_Brep& b, int along, const std::vector<double>& at, int w)
{
    std::vector<std::pair<double, double>> out;
    for (const auto& cut : cutsOf(Inside(b), along, at, w)) out.push_back(cut.empty() ? std::make_pair(1.0, 0.0) : std::make_pair(cut.front().lo, cut.front().hi));
    return out;
}

std::vector<HoleSpot> holeSpots(const ON_Brep& b, int a, int along, const std::vector<ON_3dPoint>& centres, double most)
{
    const Inside in(b);
    const int w = 3 - a - along;
    std::vector<double> stations;
    for (const ON_3dPoint& c : centres) stations.push_back(c[along]);
    const auto cuts = cutsOf(in, along, stations, w);
    ON_3dVector da(0, 0, 0);
    da[a] = 1;
    const double before = in.box.m_min[a] - 0.01 * std::max(in.box.Diagonal().Length(), 1e-9);
    // Does the line along `a` through p meet the shape (p inside the shape's outline seen along `a`)?
    auto meets = [&](ON_3dPoint p) {
        p[a] = before;
        return in.crossings(p, da) > 0;
    };
    std::vector<HoleSpot> out;
    for (size_t i = 0; i < centres.size(); ++i) {
        HoleSpot h;
        h.centre = centres[i];
        if (!cuts[i].empty()) {
            const double mid = 0.5 * (cuts[i].front().lo + cuts[i].front().hi);  // the body there: its widest stretch across
            h.moved = std::fabs(mid - h.centre[w]) > 0.01 * std::max(in.box.m_max[w] - in.box.m_min[w], 1e-9);
            if (h.moved) h.centre[w] = mid;
        }
        if (meets(h.centre) && most > 0) {
            // Outward in 16 directions square to `a`, in 12 steps up to `most`; the first step outside is halved 8 times.
            h.room = most;
            for (int k = 0; k < 16; ++k) {
                const double ang = 2 * ON_PI * double(k) / 16.0;
                ON_3dVector dir(0, 0, 0);
                dir[along] = std::cos(ang), dir[w] = std::sin(ang);
                double inside = 0, outside = -1;
                for (int j = 1; j <= 12 && outside < 0; ++j) {
                    const double r = most * double(j) / 12.0;
                    if (r > h.room) break;  // another direction is already nearer
                    if (meets(h.centre + r * dir)) inside = r;
                    else outside = r;
                }
                if (outside < 0) continue;
                for (int j = 0; j < 8; ++j) {
                    const double r = 0.5 * (inside + outside);
                    if (meets(h.centre + r * dir)) inside = r;
                    else outside = r;
                }
                h.room = std::min(h.room, inside);
            }
        }
        out.push_back(h);
    }
    return out;
}

void addSculptMeasures(std::vector<MeasureKind>& v)
{
    auto put = [&](const char* name, const char* what, const char* unit, MeasureFn fn) {
        for (MeasureKind& k : v)
            if (k.name == name) {
                k = {name, what, unit, std::move(fn)};
                return;
            }
        v.push_back({name, what, unit, std::move(fn)});
    };
    auto needBrep = [](const FitShape& s, std::string& why) {
        if (s.brep()) return true;
        why = "the shape is not a polysurface";
        return false;
    };
    put("pieces", "separate pieces (faces joined through shared edges): slabs, blocks, units, lines", "count", [needBrep](const FitShape& s, double& v, std::string& why) {
        if (!needBrep(s, why)) return false;
        v = pieceCount(s.geometry());
        return true;
    });
    put("repeat", "the most pieces that are the same (box sides and area within 2 %): a module repeated", "count",
        [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            const ON_Brep& b = *s.brep();
            std::vector<std::array<double, 4>> sig;
            for (const auto& fs : piecesOf(b)) {
                ON_BoundingBox bb;
                double area = 0;
                for (int f : fs) {
                    bb.Union(b.m_F[f].BoundingBox());
                    std::unique_ptr<ON_Brep> one(b.DuplicateFace(f, false));
                    if (one) area += brepAreaQuick(*one);
                }
                double d[3] = {bb.Diagonal().x, bb.Diagonal().y, bb.Diagonal().z};
                std::sort(d, d + 3);
                sig.push_back({d[0], d[1], d[2], area});
            }
            int best = sig.empty() ? 0 : 1;
            for (size_t i = 0; i < sig.size(); ++i) {
                int same = 0;
                for (size_t j = 0; j < sig.size(); ++j) {
                    bool eq = true;
                    for (int k = 0; k < 4; ++k)
                        if (std::fabs(sig[i][size_t(k)] - sig[j][size_t(k)]) > 0.02 * std::max(sig[i][size_t(k)], 1e-9)) eq = false;
                    same += eq;
                }
                best = std::max(best, same);
            }
            v = best;
            return true;
        });
    put("slab_levels", "flat faces lying in parallel planes (the most common flat direction), counted by level: a stack of slices", "count",
        [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            const ON_Brep& b = *s.brep();
            std::vector<std::pair<ON_3dVector, double>> planes;  // normal (made to point one way), offset
            std::vector<double> areas;
            for (int fi = 0; fi < b.m_F.Count(); ++fi) {
                ON_Plane p;
                if (!b.m_F[fi].IsPlanar(&p, std::max(s.tol(), 1e-6))) continue;
                ON_3dVector n = p.zaxis;
                if (n.z < -1e-9 || (std::fabs(n.z) < 1e-9 && (n.y < -1e-9 || (std::fabs(n.y) < 1e-9 && n.x < 0)))) n = -n;
                planes.push_back({n, n * ON_3dVector(p.origin)});
                std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
                areas.push_back(one ? brepAreaQuick(*one) : 0);
            }
            if (planes.empty()) return v = 0, true;
            // The direction with the most flat area.
            size_t best = 0;
            double bestA = -1;
            for (size_t i = 0; i < planes.size(); ++i) {
                double a = 0;
                for (size_t j = 0; j < planes.size(); ++j)
                    if (planes[i].first * planes[j].first > std::cos(3 * ON_PI / 180)) a += areas[j];
                if (a > bestA) bestA = a, best = i;
            }
            std::vector<double> offs;
            for (const auto& [n, o] : planes)
                if (n * planes[best].first > std::cos(3 * ON_PI / 180)) offs.push_back(o);
            std::sort(offs.begin(), offs.end());
            const double gap = 0.004 * std::max(s.side(0), 1e-9);
            int levels = 0;
            for (size_t i = 0; i < offs.size(); ++i)
                if (i == 0 || offs[i] - offs[i - 1] > gap) ++levels;
            v = levels;
            return true;
        });
    put("twist", "degrees the section turns from one end of the long side to the other (its long direction, where the section is not round)",
        "degrees", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            const auto pts = meshPoints(*s.brep());
            if (pts.size() < 20) return why = "too few points to read", false;
            const ON_BoundingBox bb = s.box();
            double d[3] = {bb.Diagonal().x, bb.Diagonal().y, bb.Diagonal().z};
            const int a = d[0] >= d[1] && d[0] >= d[2] ? 0 : d[1] >= d[2] ? 1 : 2, p = (a + 1) % 3, q = (a + 2) % 3;
            const int bins = 10;
            std::vector<double> ang;
            for (int k = 0; k < bins; ++k) {
                const double lo = bb.m_min[a] + d[a] * k / bins, hi = bb.m_min[a] + d[a] * (k + 1) / bins;
                double mx = 0, my = 0;
                int n = 0;
                for (const auto& P : pts)
                    if (P[a] >= lo && P[a] <= hi) mx += P[p], my += P[q], ++n;
                if (n < 6) continue;
                mx /= n, my /= n;
                double sxx = 0, syy = 0, sxy = 0;
                for (const auto& P : pts)
                    if (P[a] >= lo && P[a] <= hi) {
                        const double x = P[p] - mx, y = P[q] - my;
                        sxx += x * x, syy += y * y, sxy += x * y;
                    }
                const double tr = sxx + syy, det = sxx * syy - sxy * sxy;
                const double l1 = 0.5 * tr + std::sqrt(std::max(0.0, 0.25 * tr * tr - det)), l2 = tr - l1;
                if (!(l2 > 0) || l1 / l2 < 1.3) continue;  // round: no direction to read
                ang.push_back(0.5 * std::atan2(2 * sxy, sxx - syy) * 180 / ON_PI);
            }
            if (ang.size() < 2) return v = 0, true;
            double total = 0, lo = 0, hi = 0;
            for (size_t i = 1; i < ang.size(); ++i) {
                double dd = ang[i] - ang[i - 1];
                while (dd > 90) dd -= 180;
                while (dd < -90) dd += 180;
                total += dd;
                lo = std::min(lo, total), hi = std::max(hi, total);
            }
            v = hi - lo;
            return true;
        });
    put("developable_share", "the share of the surface that could be bent from flat sheet (no double curvature: planes, cylinders, ruled bands)",
        "share", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            const Samples smp = curvatureSamples(*s.brep(), s.box().Diagonal().Length());
            v = smp.area > 0 ? smp.developable / smp.area : 0;
            return true;
        });
    put("concave_share", "the share of the surface hollowed inward (a dish or a blind void seen from outside), tighter than half the size; the wall of a hole "
                         "right through is not counted (through_holes counts those)",
        "share",
        [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            const Samples smp = curvatureSamples(*s.brep(), s.box().Diagonal().Length());
            v = smp.area > 0 ? smp.concave / smp.area : 0;
            return true;
        });
    put("axis_aligned_share", "the share of the surface that is flat and square to x, y or z (blocks, boxes)", "share",
        [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            const ON_Brep& b = *s.brep();
            double all = 0, sq = 0;
            for (int fi = 0; fi < b.m_F.Count(); ++fi) {
                std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
                const double a = one ? brepAreaQuick(*one) : 0;
                all += a;
                ON_Plane p;
                if (!b.m_F[fi].IsPlanar(&p, std::max(s.tol(), 1e-6))) continue;
                const ON_3dVector n = p.zaxis;
                if (std::max({std::fabs(n.x), std::fabs(n.y), std::fabs(n.z)}) > std::cos(3 * ON_PI / 180)) sq += a;
            }
            v = all > 0 ? sq / all : 0;
            return true;
        });
    put("thickness_share", "how thick its material is (twice the volume over the area) against its longest side: a plate or a line is thin, "
                           "a mass thick (a sheet with no volume: 0)",
        "share", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            const ON_Brep& b = *s.brep();
            const double area = brepAreaQuick(b);
            const double vol = b.IsSolid() ? std::fabs(brepVolume(b).value) : 0;
            v = area > 0 && s.side(0) > 0 ? 2 * vol / area / s.side(0) : 0;
            return true;
        });
    put("upright", "its height over its larger width (more than 1: it stands up)", "ratio", [](const FitShape& s, double& v, std::string& why) {
        const ON_BoundingBox bb = s.box();
        if (!bb.IsValid()) return why = "no size", false;
        const double w = std::max(bb.Diagonal().x, bb.Diagonal().y);
        v = w > 0 ? bb.Diagonal().z / w : 0;
        return true;
    });
    put("creases", "sharp edges inside the surface (faces meeting at more than 8 degrees, where two faces join): folds and corners", "count",
        [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            const ON_Brep& b = *s.brep();
            int n = 0;
            for (int ei = 0; ei < b.m_E.Count(); ++ei) {
                const ON_BrepEdge& e = b.m_E[ei];
                if (e.m_ti.Count() != 2) continue;
                const ON_BrepTrim& t0 = b.m_T[e.m_ti[0]];
                const ON_BrepTrim& t1 = b.m_T[e.m_ti[1]];
                if (t0.FaceIndexOf() == t1.FaceIndexOf()) continue;
                const ON_3dPoint uv0 = t0.PointAt(t0.Domain().Mid()), uv1 = t1.PointAt(t1.Domain().Mid());
                ON_3dVector n0 = b.m_F[t0.FaceIndexOf()].NormalAt(uv0.x, uv0.y), n1 = b.m_F[t1.FaceIndexOf()].NormalAt(uv1.x, uv1.y);
                if (b.m_F[t0.FaceIndexOf()].m_bRev) n0 = -n0;
                if (b.m_F[t1.FaceIndexOf()].m_bRev) n1 = -n1;
                if (!n0.Unitize() || !n1.Unitize()) continue;
                if (std::acos(std::clamp(n0 * n1, -1.0, 1.0)) * 180 / ON_PI > 8) ++n;
            }
            v = n;
            return true;
        });
}

}  // namespace dn::form
