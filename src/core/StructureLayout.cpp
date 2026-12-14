// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52C: a candidate structural system drawn on a form. See StructureLayout.h. Our own code and our own reading of
// public, textbook layouts (grid shells, ribs, arches, waffles, trusses, space frames, diagrids, frames); concept only.
#include "core/StructureLayout.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

#include "core/IsoRemesh.h"
#include "core/Meshing.h"
#include "core/OffsetSrf.h"
#include "core/ShellCurved.h"
#include "core/SplitIso.h"
#include "core/SubD.h"
#include "core/VoxelField.h"

namespace dn::structure {

namespace {

const char* kLayoutText =
#include "core/StructLayoutData.inc"
    ;

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

long long edgeKey(int a, int b) { return (static_cast<long long>(std::min(a, b)) << 32) | static_cast<unsigned>(std::max(a, b)); }

// ---------------------------------------------------------------- the form as one welded mesh

struct FormMesh {
    std::vector<ON_3dPoint> p;
    std::vector<std::array<int, 3>> t;
    std::vector<ON_3dVector> tn;  // triangle normals
    ON_Mesh mesh() const
    {
        ON_Mesh m;
        for (const ON_3dPoint& q : p) m.m_V.Append(ON_3fPoint(q));
        for (const auto& f : t) m.SetTriangle(m.m_F.Count(), f[0], f[1], f[2]);
        m.ComputeFaceNormals();
        m.ComputeVertexNormals();
        return m;
    }
};

void addMeshTo(FormMesh& fm, const ON_Mesh& m)
{
    const int base = int(fm.p.size());
    for (int i = 0; i < m.m_V.Count(); ++i) fm.p.push_back(m.Vertex(i));
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        fm.t.push_back({base + f.vi[0], base + f.vi[1], base + f.vi[2]});
        if (f.IsQuad()) fm.t.push_back({base + f.vi[0], base + f.vi[2], base + f.vi[3]});
    }
}

void weldForm(FormMesh& fm, double q)
{
    std::map<std::array<long long, 3>, int> at;
    std::vector<int> remap(fm.p.size());
    std::vector<ON_3dPoint> np;
    for (size_t i = 0; i < fm.p.size(); ++i) {
        const std::array<long long, 3> k{std::llround(fm.p[i].x / q), std::llround(fm.p[i].y / q), std::llround(fm.p[i].z / q)};
        const auto it = at.find(k);
        if (it != at.end()) remap[i] = it->second;
        else {
            remap[i] = int(np.size());
            at[k] = remap[i];
            np.push_back(fm.p[i]);
        }
    }
    std::vector<std::array<int, 3>> nt;
    for (auto f : fm.t) {
        for (int& v : f) v = remap[size_t(v)];
        if (f[0] != f[1] && f[1] != f[2] && f[0] != f[2]) nt.push_back(f);
    }
    fm.p = std::move(np);
    fm.t = std::move(nt);
    fm.tn.clear();
    for (const auto& f : fm.t) {
        ON_3dVector n = ON_CrossProduct(fm.p[size_t(f[1])] - fm.p[size_t(f[0])], fm.p[size_t(f[2])] - fm.p[size_t(f[0])]);
        n.Unitize();
        fm.tn.push_back(n);
    }
}

// Chains segments (pairs of point keys) into polylines: each run as long as it goes on without a branch.
std::vector<std::vector<int>> chainKeys(const std::vector<std::pair<long long, long long>>& segs)
{
    std::unordered_map<long long, std::vector<int>> at;
    for (int i = 0; i < int(segs.size()); ++i) {
        at[segs[size_t(i)].first].push_back(i);
        at[segs[size_t(i)].second].push_back(i);
    }
    std::vector<char> used(segs.size(), 0);
    std::vector<std::vector<int>> out;  // segment indices in order, with a flag folded in the sign (reversed: ~i)
    for (int s0 = 0; s0 < int(segs.size()); ++s0) {
        if (used[size_t(s0)]) continue;
        used[size_t(s0)] = 1;
        std::vector<int> chain{s0};
        // forward from second, backward from first
        for (int dir = 0; dir < 2; ++dir) {
            long long end = dir == 0 ? segs[size_t(s0)].second : segs[size_t(s0)].first;
            for (;;) {
                const auto it = at.find(end);
                if (it == at.end() || it->second.size() != 2) break;
                int next = -1;
                for (int c : it->second)
                    if (!used[size_t(c)]) next = c;
                if (next < 0) break;
                used[size_t(next)] = 1;
                const bool fwd = segs[size_t(next)].first == end;
                end = fwd ? segs[size_t(next)].second : segs[size_t(next)].first;
                if (dir == 0) chain.push_back(fwd ? next : ~next);
                else chain.insert(chain.begin(), fwd ? ~next : next);
            }
        }
        out.push_back(std::move(chain));
    }
    return out;
}

// ---------------------------------------------------------------- the line network: nodes and panels

struct NetLine {
    std::vector<ON_2dPoint> q;  // the line in a flat frame (a face's scaled (u, v), or plan)
    ON_Polyline p;              // in space (the same points)
    int family = 0;
    int group = 0;  // lines of different groups never meet (different faces)
};

struct NetCount {
    std::vector<ON_3dPoint> nodes;
    int panels = 0, nonPlanar = 0;
    double maxWarp = 0;
    std::vector<std::pair<float, float>> warps;  // card 52D: each panel's warp and diagonal
};

double warpOf(const std::vector<ON_3dPoint>& c, double& diag)
{
    diag = 0;
    for (size_t i = 0; i < c.size(); ++i)
        for (size_t j = i + 1; j < c.size(); ++j) diag = std::max(diag, c[i].DistanceTo(c[j]));
    if (c.size() < 4) return 0;
    ON_3dVector n(0, 0, 0);
    ON_3dPoint m(0, 0, 0);
    for (size_t i = 0; i < c.size(); ++i) {
        const ON_3dPoint &a = c[i], &b = c[(i + 1) % c.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
        m += a;
    }
    m /= double(c.size());
    if (!n.Unitize()) return 0;
    double w = 0;
    for (const ON_3dPoint& p : c) w = std::max(w, std::fabs((p - m) * n));
    return w;
}

void countPanel(NetCount& out, const std::vector<ON_3dPoint>& c)
{
    double diag = 0;
    const double w = warpOf(c, diag);
    ++out.panels;
    out.maxWarp = std::max(out.maxWarp, w);
    if (w > kWarpShare * diag) ++out.nonPlanar;
    out.warps.push_back({float(w), float(diag)});
}

NetCount network(const std::vector<NetLine>& lines, double spacing, bool sameFamily = false)
{
    NetCount out;
    struct Seg {
        int line, k;
        ON_2dPoint a, b;
    };
    std::vector<Seg> segs;
    ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
    double meanLen = 0;
    for (int i = 0; i < int(lines.size()); ++i)
        for (int k = 0; k + 1 < int(lines[size_t(i)].q.size()); ++k) {
            const Seg s{i, k, lines[size_t(i)].q[size_t(k)], lines[size_t(i)].q[size_t(k + 1)]};
            segs.push_back(s);
            meanLen += s.a.DistanceTo(s.b);
            lo.x = std::min({lo.x, s.a.x, s.b.x}), lo.y = std::min({lo.y, s.a.y, s.b.y});
            hi.x = std::max({hi.x, s.a.x, s.b.x}), hi.y = std::max({hi.y, s.a.y, s.b.y});
        }
    if (segs.empty()) return out;
    meanLen /= double(segs.size());
    const double cell = std::max({meanLen * 3, (hi.x - lo.x) / 200, (hi.y - lo.y) / 200, 1e-12});
    std::unordered_map<long long, std::vector<int>> buckets;
    auto bkey = [&](long long x, long long y) { return (x << 32) ^ (y & 0xffffffff); };
    for (int s = 0; s < int(segs.size()); ++s) {
        const Seg& g = segs[size_t(s)];
        const long long x0 = std::llround(std::floor((std::min(g.a.x, g.b.x) - lo.x) / cell)), x1 = std::llround(std::floor((std::max(g.a.x, g.b.x) - lo.x) / cell));
        const long long y0 = std::llround(std::floor((std::min(g.a.y, g.b.y) - lo.y) / cell)), y1 = std::llround(std::floor((std::max(g.a.y, g.b.y) - lo.y) / cell));
        for (long long x = x0; x <= x1; ++x)
            for (long long y = y0; y <= y1; ++y) buckets[bkey(x, y)].push_back(s);
    }
    // ---- crossings
    struct Cross {
        int node;
        double t;  // along the line: segment index + fraction
    };
    std::vector<std::vector<Cross>> on(lines.size());
    std::vector<ON_3dPoint> nodeP;
    std::vector<ON_2dPoint> nodeQ;
    std::set<std::pair<int, int>> tested;
    const double merge = spacing * 1e-4;
    std::map<std::array<long long, 3>, int> nodeAt;
    auto nodeFor = [&](const ON_3dPoint& p, const ON_2dPoint& q) {
        const std::array<long long, 3> k{std::llround(p.x / merge), std::llround(p.y / merge), std::llround(p.z / merge)};
        const auto it = nodeAt.find(k);
        if (it != nodeAt.end()) return it->second;
        nodeAt[k] = int(nodeP.size());
        nodeP.push_back(p);
        nodeQ.push_back(q);
        return int(nodeP.size() - 1);
    };
    for (const auto& [bk, list] : buckets)
        for (size_t a = 0; a < list.size(); ++a)
            for (size_t b = a + 1; b < list.size(); ++b) {
                const Seg &s1 = segs[size_t(list[a])], &s2 = segs[size_t(list[b])];
                const NetLine &l1 = lines[size_t(s1.line)], &l2 = lines[size_t(s2.line)];
                if (s1.line == s2.line || l1.group != l2.group || (!sameFamily && l1.family == l2.family)) continue;
                if (!tested.insert({std::min(list[a], list[b]), std::max(list[a], list[b])}).second) continue;
                const ON_2dVector d1 = s1.b - s1.a, d2 = s2.b - s2.a;
                const double den = d1.x * d2.y - d1.y * d2.x;
                if (std::fabs(den) < 1e-300) continue;
                const ON_2dVector w = s2.a - s1.a;
                const double t = (w.x * d2.y - w.y * d2.x) / den, u = (w.x * d1.y - w.y * d1.x) / den;
                const bool last1 = s1.k + 2 == int(l1.q.size()), last2 = s2.k + 2 == int(l2.q.size());
                if (t < 0 || u < 0 || (last1 ? t > 1 : t >= 1) || (last2 ? u > 1 : u >= 1)) continue;
                const ON_3dPoint p1 = l1.p[s1.k] + t * (l1.p[s1.k + 1] - l1.p[s1.k]);
                const ON_3dPoint p2 = l2.p[s2.k] + u * (l2.p[s2.k + 1] - l2.p[s2.k]);
                const int n = nodeFor(0.5 * (p1 + p2), s1.a + t * d1);
                on[size_t(s1.line)].push_back({n, s1.k + t});
                on[size_t(s2.line)].push_back({n, s2.k + u});
            }
    out.nodes = nodeP;
    // ---- edges between neighbouring crossings, and the faces they close
    struct Half {
        int from, to, twin;
        double angle;
    };
    std::vector<Half> half;
    std::vector<std::vector<int>> around(nodeP.size());
    auto dirAt = [&](const NetLine& l, double t, bool forward) {
        const int k = std::clamp(int(std::floor(t)), 0, int(l.q.size()) - 2);
        ON_2dVector d = l.q[size_t(k + 1)] - l.q[size_t(k)];
        return forward ? d : -d;
    };
    for (size_t i = 0; i < lines.size(); ++i) {
        auto& c = on[i];
        std::sort(c.begin(), c.end(), [](const Cross& a, const Cross& b) { return a.t < b.t; });
        for (size_t k = 0; k + 1 < c.size(); ++k) {
            if (c[k].node == c[k + 1].node) continue;
            const ON_2dVector da = dirAt(lines[i], c[k].t, true), db = dirAt(lines[i], c[k + 1].t, false);
            const int h = int(half.size());
            half.push_back({c[k].node, c[k + 1].node, h + 1, std::atan2(da.y, da.x)});
            half.push_back({c[k + 1].node, c[k].node, h, std::atan2(db.y, db.x)});
            around[size_t(c[k].node)].push_back(h);
            around[size_t(c[k + 1].node)].push_back(h + 1);
        }
    }
    std::vector<int> posAt(half.size(), 0);
    for (auto& a : around) {
        std::sort(a.begin(), a.end(), [&](int x, int y) { return half[size_t(x)].angle < half[size_t(y)].angle; });
        for (size_t i = 0; i < a.size(); ++i) posAt[size_t(a[i])] = int(i);
    }
    std::vector<char> seen(half.size(), 0);
    for (size_t h0 = 0; h0 < half.size(); ++h0) {
        if (seen[h0]) continue;
        std::vector<int> face;
        int h = int(h0);
        bool ok = true;
        while (!seen[size_t(h)]) {
            seen[size_t(h)] = 1;
            face.push_back(half[size_t(h)].from);
            if (face.size() > 12) ok = false;
            const int tw = half[size_t(h)].twin;
            const auto& a = around[size_t(half[size_t(tw)].from)];
            const int p = posAt[size_t(tw)];
            h = a[size_t((p - 1 + int(a.size())) % int(a.size()))];
        }
        if (!ok || face.size() < 3 || face.size() > 8) continue;
        double area = 0;
        for (size_t i = 0; i < face.size(); ++i) {
            const ON_2dPoint &a = nodeQ[size_t(face[i])], &b = nodeQ[size_t(face[(i + 1) % face.size()])];
            area += a.x * b.y - b.x * a.y;
        }
        if (area <= 0) continue;
        std::vector<ON_3dPoint> c;
        for (int n : face) c.push_back(nodeP[size_t(n)]);
        double diag = 0;
        warpOf(c, diag);
        if (diag > 4 * spacing) continue;  // a hole or the outside, not a panel
        countPanel(out, c);
    }
    return out;
}

// ---------------------------------------------------------------- sizes and recipes

const json::Value& data()
{
    static const json::Value v = [] {
        std::string why;
        auto p = json::parse(kLayoutText, &why);
        return p ? *p : json::Value::object();
    }();
    return v;
}

const json::Value* recipeOf(const std::string& id)
{
    const json::Value* s = data().get("systems");
    return s ? s->get(id) : nullptr;
}

}  // namespace

// The divisor a 52A size is taken at: the middle of its range (of / lo and of / hi averaged), or, a gridshell member's
// ("by": "curvature"), from lo when the form is flat (rise/span 0.1 or less) to hi when it is well curved (0.35 or more):
// a well curved grid carries more by its shape and less by bending.
double sizeDivisor(const SizeRule& r, const Features& f)
{
    if (!(r.lo > 0) || !(r.hi > 0)) return 1;
    if (r.by == "curvature") {
        const double t = std::clamp((f.riseSpan - 0.1) / 0.25, 0.0, 1.0);
        return r.lo + t * (r.hi - r.lo);
    }
    return 2 / (1 / r.lo + 1 / r.hi);
}

namespace {

// The middle of a 52A size in millimetres.
double sizeRuleMm(const SizeRule& r, const Features& f, double mpu)
{
    if (r.of == "fixed") return 0.5 * (r.lo + r.hi);
    double of = r.of == "cantilever" ? f.cantilever : r.of == "rise" ? f.rise : (f.span > 0 ? f.span : f.size);
    of *= mpu * 1000;
    if (!(of > 0) || !(r.lo > 0) || !(r.hi > 0)) return r.minMm;
    return std::max(of / sizeDivisor(r, f), r.minMm);
}

// A size in millimetres from a rule: a list of 52A size names, {of, divisor}, {mm}; 0 when none applies.
double ruleMm(const json::Value* rule, const System& sys, const MaterialRule* mat, const Features& f, double mpu)
{
    if (!rule) return 0;
    if (rule->isArray()) {
        for (const json::Value& n : rule->items) {
            if (!n.isString()) continue;
            const std::string want = lower(n.s);
            auto look = [&](const MaterialRule* m) -> double {
                if (!m) return 0;
                for (const SizeRule& r : m->sizes)
                    if (lower(r.member) == want) return sizeRuleMm(r, f, mpu);
                return 0;
            };
            if (const double v = look(mat); v > 0) return v;
        }
        for (const json::Value& n : rule->items) {
            if (!n.isString()) continue;
            for (const MaterialRule& m : sys.materials)
                for (const SizeRule& r : m.sizes)
                    if (lower(r.member) == lower(n.s)) return sizeRuleMm(r, f, mpu);
        }
        return 0;
    }
    if (rule->isObject()) {
        if (const json::Value* mm = rule->get("mm"); mm && mm->isNumber()) return mm->n;
        const std::string of = rule->str("of", "span");
        const double div = rule->num("divisor", 0);
        if (div > 0) {
            double base = of == "cantilever" ? f.cantilever : of == "rise" ? f.rise : (f.span > 0 ? f.span : f.size);
            return base * mpu * 1000 / div;
        }
    }
    if (rule->isNumber()) return rule->n;
    return 0;
}

struct RoleSize {
    std::string section;
    double depthMm = 0;
    bool set = false;
};

RoleSize roleSize(const json::Value* recipe, const char* role, const System& sys, const MaterialRule* mat, const std::string& material, const Features& f,
                  double mpu)
{
    RoleSize rs;
    const json::Value* r = recipe ? recipe->get(role) : nullptr;
    if (!r || !r->isObject()) return rs;
    rs.set = true;
    if (const json::Value* sec = r->get("section"); sec && sec->isObject()) {
        rs.section = sec->str(material);
        if (rs.section.empty()) rs.section = sec->str("*");
        if (rs.section.empty() && !sec->fields.empty()) rs.section = sec->fields.front().second.s;
    }
    double mm = ruleMm(r->get("depth"), sys, mat, f, mpu);
    if (!(mm > 0)) mm = ruleMm(r->get("fallback"), sys, mat, f, mpu);
    mm *= r->num("factor", 1);
    mm = std::max(mm, r->num("min_mm", 0));
    rs.depthMm = mm;
    return rs;
}

// ---------------------------------------------------------------- the work

struct Faces {
    std::vector<std::shared_ptr<ON_Brep>> breps;
    struct F {
        const ON_Brep* b;
        int fi;
        double flip;  // -1: the face's normal points down/in (made to point up/out)
        double su = 1, sv = 1;  // a parameter step's length in space (to make (u, v) roughly square)
    };
    std::vector<F> faces;
};

class Builder {
public:
    Builder(const LayoutRequest& rq, LayoutResult& R, const System& sys) : rq(rq), R(R), sys(sys) {}

    const LayoutRequest& rq;
    LayoutResult& R;
    const System& sys;
    const json::Value* recipe = nullptr;
    const MaterialRule* mat = nullptr;
    std::string material;
    double mpu = 0.001, size = 1, tol = 1e-3, groundZ = 0;
    FormMesh form;    // welded, without the faces lying on the ground
    FormMesh upper;   // what a roof system works on (no downward faces of closed forms)
    std::unique_ptr<TriangleTree> tree;
    std::unique_ptr<TriangleTree> upperTree;
    Faces nurbs;
    bool closedForm = false;
    std::vector<ON_Polyline> freeEdges;  // the form's open edges off the ground

    double mmToUnits(double mm) const { return mm / 1000 / mpu; }
    double mToUnits(double m) const { return m / mpu; }

    RoleSize roleOf(const char* role) const { return roleSize(recipe, role, sys, mat, material, R.read.f, mpu); }
    Member member(const ON_Polyline& pl, Role role, const RoleSize& rs, const std::string& what, double widthFactor = -1) const
    {
        Member m;
        m.line = pl;
        m.role = role;
        m.section = rs.section.empty() ? "square_tube" : rs.section;
        m.what = what;
        m.depth = mmToUnits(rs.depthMm > 0 ? rs.depthMm : 150);
        const Section* s = sectionNamed(m.section);
        m.width = m.depth * (widthFactor > 0 ? widthFactor : s ? s->width : 1);
        return m;
    }
    void add(Member m)
    {
        if (m.line.Count() < 2 || !(m.line.Length() > tol)) return;
        R.members.push_back(std::move(m));
    }
    void note(const std::string& en, const std::string& zh)
    {
        R.notes.push_back(en);
        R.notesZh.push_back(zh);
    }

    // ---- preparing the form
    bool prepare()
    {
        const Features& f = R.read.f;
        size = std::max(f.size, 1e-9);
        tol = rq.tolerance > 0 ? rq.tolerance : size * 1e-4;
        groundZ = f.groundZ;
        FormMesh all;
        for (const auto& g : rq.forms) {
            if (!g) continue;
            ON_Mesh m;
            std::shared_ptr<ON_Brep> brep;
            if (const auto* b = ON_Brep::Cast(g.get())) brep = std::make_shared<ON_Brep>(*b);
            else if (const auto* e = ON_Extrusion::Cast(g.get())) {
                if (ON_Brep* b2 = e->BrepForm()) brep.reset(b2);
            } else if (const auto* mm = ON_Mesh::Cast(g.get())) m = *mm;
            else if (const auto* sd = ON_SubD::Cast(g.get())) {
                m = subdSurfaceMesh(*sd);
                if (auto b3 = subdToBrep(*sd, tol)) brep = std::shared_ptr<ON_Brep>(b3.release());
            }
            if (brep && !ON_SubD::Cast(g.get())) {
                MeshSettings set = meshQuality(*brep, 0);
                set.maxAngle = 10;
                m = closedMesh(*brep, set);
            }
            if (brep) {
                if (brep->IsSolid()) closedForm = true;
                nurbs.breps.push_back(brep);
            } else if (m.IsClosed())
                closedForm = true;
            if (m.m_F.Count()) addMeshTo(all, m);
        }
        weldForm(all, size * 1e-6);
        if (all.t.empty()) {
            R.error = "StructureLayout: the form gives no faces to lay a structure on.";
            return false;
        }
        const double gt = std::max(size * 0.002, tol);
        for (size_t i = 0; i < all.t.size(); ++i) {
            const auto& tr = all.t[i];
            const bool ground = all.p[size_t(tr[0])].z - groundZ < gt && all.p[size_t(tr[1])].z - groundZ < gt && all.p[size_t(tr[2])].z - groundZ < gt &&
                                std::fabs(all.tn[i].z) > 0.9;
            if (ground && !f.onTerrain) continue;
            form.t.push_back(tr);
            if (!(closedForm && all.tn[i].z < -0.3)) upper.t.push_back(tr);
        }
        form.p = all.p;
        upper.p = all.p;
        weldForm(form, size * 1e-7);
        weldForm(upper, size * 1e-7);
        if (form.t.empty()) {
            R.error = "StructureLayout: the form has no faces off the ground.";
            return false;
        }
        const ON_Mesh fm = form.mesh(), um = upper.mesh();
        tree = std::make_unique<TriangleTree>(trianglesOfMeshes({&fm}));
        upperTree = std::make_unique<TriangleTree>(trianglesOfMeshes({&um}));
        // The open edges off the ground.
        {
            std::map<long long, int> count;
            for (const auto& tr : form.t)
                for (int k = 0; k < 3; ++k) ++count[edgeKey(tr[size_t(k)], tr[size_t((k + 1) % 3)])];
            std::vector<std::pair<long long, long long>> segs;
            for (const auto& [k, c] : count) {
                if (c != 1) continue;
                const int a = int(k >> 32), b = int(k & 0xffffffff);
                if (form.p[size_t(a)].z - groundZ < gt && form.p[size_t(b)].z - groundZ < gt) continue;
                segs.push_back({a, b});
            }
            for (const auto& chain : chainKeys(segs)) {
                ON_Polyline pl;
                for (size_t i = 0; i < chain.size(); ++i) {
                    const int s = chain[i] >= 0 ? chain[i] : ~chain[i];
                    const bool fwd = chain[i] >= 0;
                    const long long a = fwd ? segs[size_t(s)].first : segs[size_t(s)].second, b = fwd ? segs[size_t(s)].second : segs[size_t(s)].first;
                    if (i == 0) pl.Append(form.p[size_t(a)]);
                    pl.Append(form.p[size_t(b)]);
                }
                if (pl.Count() >= 2 && pl.Length() > 2 * gt) freeEdges.push_back(pl);
            }
        }
        // NURBS faces to lay on-surface grids on.
        for (const auto& b : nurbs.breps) {
            int orient = b->IsSolid() ? b->SolidOrientation() : 0;
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                const ON_BrepFace& face = b->m_F[fi];
                const ON_Surface* s = face.SurfaceOf();
                if (!s) continue;
                const ON_BoundingBox fb = face.BoundingBox();
                if (fb.m_max.z - groundZ < gt && !f.onTerrain) continue;  // lying on the ground
                const ON_Interval du = s->Domain(0), dv = s->Domain(1);
                ON_3dVector n = s->NormalAt(du.Mid(), dv.Mid());
                if (face.m_bRev) n = -n;
                double flip = 1;
                if (orient != 0) {
                    if (orient < 0) n = -n, flip = -1;
                    if (n.z < -0.7) continue;  // an underside of a closed form
                } else if (n.z < 0)
                    flip = -1;
                if (face.m_bRev) flip = -flip;
                ON_3dPoint p;
                ON_3dVector a, c;
                s->Ev1Der(du.Mid(), dv.Mid(), p, a, c);
                Faces::F F{b.get(), fi, flip, std::max(a.Length(), 1e-12), std::max(c.Length(), 1e-12)};
                nurbs.faces.push_back(F);
            }
        }
        return true;
    }

    // The surface normal (up / out) at a point of the form.
    ON_3dVector normalNear(const ON_3dPoint& p) const
    {
        const auto n = tree->nearest(p, size);
        if (n.triangle < 0) return ON_3dVector::ZAxis;
        ON_3dVector v = tree->normal(n.triangle);
        if (closedForm) return v;  // the mesh of a closed form turns outwards
        if (v.z < 0) v = -v;
        return v;
    }

    // The form's height above a plan point: the first hit going up from the ground (an underside), or none.
    std::optional<double> underside(double x, double y) const
    {
        double t = 0;
        const ON_3dPoint from(x, y, groundZ + 0.001 * size);
        if (!tree->ray(from, ON_3dVector::ZAxis, t)) return std::nullopt;
        return from.z + t;
    }
    // The topmost point of the form above a plan point.
    std::optional<double> topAt(double x, double y) const
    {
        const ON_BoundingBox b = tree->box();
        double t = 0;
        const ON_3dPoint from(x, y, b.m_max.z + size);
        if (!tree->ray(from, -ON_3dVector::ZAxis, t)) return std::nullopt;
        return from.z - t;
    }

    // ---- sections of the upper form by vertical planes (x = c when axis 0, y = c when axis 1)
    std::vector<ON_Polyline> slice(int axis, double c, const FormMesh& m) const
    {
        std::vector<std::pair<long long, long long>> segs;
        std::unordered_map<long long, ON_3dPoint> at;
        auto val = [&](int v) { return (axis == 0 ? m.p[size_t(v)].x : axis == 1 ? m.p[size_t(v)].y : m.p[size_t(v)].z) - c; };
        for (const auto& tr : m.t) {
            double d[3];
            for (int k = 0; k < 3; ++k) {
                d[k] = val(tr[size_t(k)]);
                if (std::fabs(d[k]) < 1e-12 * size) d[k] = 1e-9 * size;
            }
            std::vector<long long> keys;
            for (int k = 0; k < 3; ++k) {
                const int a = tr[size_t(k)], b = tr[size_t((k + 1) % 3)];
                const double da = d[k], db = d[(k + 1) % 3];
                if ((da < 0) == (db < 0)) continue;
                const long long key = edgeKey(a, b);
                if (!at.count(key)) {
                    const double s = da / (da - db);
                    at[key] = m.p[size_t(a)] + s * (m.p[size_t(b)] - m.p[size_t(a)]);
                }
                keys.push_back(key);
            }
            if (keys.size() == 2) segs.push_back({keys[0], keys[1]});
        }
        std::vector<ON_Polyline> out;
        for (const auto& chain : chainKeys(segs)) {
            ON_Polyline pl;
            for (size_t i = 0; i < chain.size(); ++i) {
                const int s = chain[i] >= 0 ? chain[i] : ~chain[i];
                const bool fwd = chain[i] >= 0;
                const long long a = fwd ? segs[size_t(s)].first : segs[size_t(s)].second, b = fwd ? segs[size_t(s)].second : segs[size_t(s)].first;
                if (i == 0) pl.Append(at[a]);
                pl.Append(at[b]);
            }
            // Points closer than a hair merged.
            ON_Polyline clean;
            for (int i = 0; i < pl.Count(); ++i)
                if (!clean.Count() || clean[clean.Count() - 1].DistanceTo(pl[i]) > tol) clean.Append(pl[i]);
            if (clean.Count() >= 2 && clean.Length() > 10 * tol) out.push_back(clean);
        }
        // Run the same way (increasing along the other plan axis, or up).
        for (ON_Polyline& pl : out) {
            const ON_3dPoint &a = pl[0], &b = pl[pl.Count() - 1];
            const double ka = axis == 0 ? a.y : a.x, kb = axis == 0 ? b.y : b.x;
            if (ka > kb) pl.Reverse();
        }
        return out;
    }

    ON_BoundingBox planBox() const
    {
        ON_BoundingBox b;
        for (const auto& tr : form.t)
            for (int v : tr) b.Set(form.p[size_t(v)], true);
        return b;
    }
    // The axis the structure spans along: 0 x, 1 y (the short side unless told).
    int spanAxis() const
    {
        if (rq.direction == "x") return 0;
        if (rq.direction == "y") return 1;
        const ON_BoundingBox b = planBox();
        return (b.m_max.x - b.m_min.x) <= (b.m_max.y - b.m_min.y) ? 0 : 1;
    }
    // Plane positions every `spacing` across [lo, hi], centred.
    static std::vector<double> stations(double lo, double hi, double spacing, double margin)
    {
        std::vector<double> out;
        const double L = hi - lo - 2 * margin;
        if (!(L > 0) || !(spacing > 0)) return out;
        const int n = std::max(1, int(std::lround(L / spacing)));
        for (int i = 0; i <= n; ++i) out.push_back(lo + margin + L * i / n);
        return out;
    }

    // Resample a polyline every `step` (keeps the ends).
    static ON_Polyline resample(const ON_Polyline& pl, double step)
    {
        ON_Polyline out;
        const double L = pl.Length();
        const int n = std::max(1, int(std::lround(L / std::max(step, 1e-12))));
        for (int i = 0; i <= n; ++i) {
            const double target = L * i / n;
            double acc = 0;
            for (int k = 0; k + 1 < pl.Count(); ++k) {
                const double s = pl[k].DistanceTo(pl[k + 1]);
                if (acc + s >= target - 1e-12 || k + 2 == pl.Count()) {
                    const double w = s > 0 ? std::clamp((target - acc) / s, 0.0, 1.0) : 0;
                    out.Append(pl[k] + w * (pl[k + 1] - pl[k]));
                    break;
                }
                acc += s;
            }
        }
        return out;
    }

    void addSurfaceLines(const std::vector<ON_Polyline>& lines, Role role, const RoleSize& rs, const std::string& what)
    {
        for (const ON_Polyline& pl : lines) {
            Member m = member(pl, role, rs, what);
            for (int i = 0; i < pl.Count(); ++i) m.up.push_back(normalNear(pl[i]));
            add(std::move(m));
        }
    }

    // ---- grids on the NURBS faces

    // Equal-length parameters of a face's surface along `dir` at about `spacing`.
    static std::vector<double> evenParams(const ON_Surface& s, int dir, double spacing, double atOther = ON_UNSET_VALUE)
    {
        const ON_Interval d = s.Domain(dir), o = s.Domain(1 - dir);
        const double other = atOther == ON_UNSET_VALUE ? o.Mid() : atOther;
        const int n = 96;
        std::vector<double> t(n + 1), len(n + 1, 0);
        ON_3dPoint last;
        for (int i = 0; i <= n; ++i) {
            t[size_t(i)] = d.ParameterAt(double(i) / n);
            const ON_3dPoint p = dir == 0 ? s.PointAt(t[size_t(i)], other) : s.PointAt(other, t[size_t(i)]);
            if (i) len[size_t(i)] = len[size_t(i - 1)] + p.DistanceTo(last);
            last = p;
        }
        const int cells = std::max(1, int(std::lround(len.back() / std::max(spacing, 1e-12))));
        std::vector<double> out;
        for (int k = 0; k <= cells; ++k) {
            const double L = len.back() * k / cells;
            size_t i = size_t(std::upper_bound(len.begin(), len.end(), L) - len.begin());
            i = std::clamp<size_t>(i, 1, size_t(n));
            const double a = len[i - 1], b = len[i];
            const double w = b > a ? (L - a) / (b - a) : 0;
            out.push_back(t[i - 1] + w * (t[i] - t[i - 1]));
        }
        return out;
    }
    // The longer of the iso lengths of a surface at its middle, per direction.
    static double isoLength(const ON_Surface& s, int dir)
    {
        const ON_Interval d = s.Domain(dir), o = s.Domain(1 - dir);
        double L = 0;
        ON_3dPoint last;
        for (int i = 0; i <= 48; ++i) {
            const double t = d.ParameterAt(i / 48.0);
            const ON_3dPoint p = dir == 0 ? s.PointAt(t, o.Mid()) : s.PointAt(o.Mid(), t);
            if (i) L += p.DistanceTo(last);
            last = p;
        }
        return L;
    }

    struct UvLine {
        std::vector<ON_2dPoint> uv;
        ON_Polyline p;
        std::vector<ON_3dVector> n;
        int family = 0;
    };
    // Isoparametric lines of a face along both directions (family 0: v constant... runs along u), cut at the trims.
    std::vector<UvLine> isoLines(const Faces::F& F, double spacing, int families = 3, std::vector<double>* pu = nullptr, std::vector<double>* pv = nullptr)
    {
        const ON_BrepFace& face = F.b->m_F[F.fi];
        const ON_Surface& s = *face.SurfaceOf();
        const bool trimmed = !F.b->FaceIsSurface(F.fi);
        std::vector<UvLine> out;
        const std::vector<double> us = evenParams(s, 0, spacing), vs = evenParams(s, 1, spacing);
        if (pu) *pu = us;
        if (pv) *pv = vs;
        for (int fam = 0; fam < 2; ++fam) {
            if (!(families & (1 << fam))) continue;
            // Family 0 runs along u (v fixed), family 1 along v (u fixed).
            const std::vector<double>& fixed = fam == 0 ? vs : us;
            const ON_Interval along = s.Domain(fam == 0 ? 0 : 1);
            const int n = std::max(16, int(std::lround(isoLength(s, fam == 0 ? 0 : 1) / spacing)) * 6);
            for (double c : fixed) {
                UvLine cur;
                cur.family = fam;
                auto flush = [&] {
                    if (cur.p.Count() >= 2 && cur.p.Length() > tol * 10) out.push_back(cur);
                    cur = UvLine();
                    cur.family = fam;
                };
                for (int k = 0; k <= n; ++k) {
                    const double a = along.ParameterAt(double(k) / n);
                    const double u = fam == 0 ? a : c, v = fam == 0 ? c : a;
                    if (trimmed && !insideTrims(face, u, v)) {
                        flush();
                        continue;
                    }
                    const ON_3dPoint p = s.PointAt(u, v);
                    if (cur.p.Count() && cur.p[cur.p.Count() - 1].DistanceTo(p) < tol) continue;
                    ON_3dVector nn = s.NormalAt(u, v);
                    nn = F.flip * nn;
                    cur.uv.push_back(ON_2dPoint(u, v));
                    cur.p.Append(p);
                    cur.n.push_back(nn);
                }
                flush();
            }
        }
        return out;
    }

    // Lines of one family cut back where they come within `keep` of a line of the same family already kept: the
    // meridians of a dome stop short of its top instead of crowding there. Taken in a spread-out order.
    static std::vector<UvLine> thin(std::vector<UvLine> lines, double keep)
    {
        std::vector<UvLine> out;
        for (int fam = 0; fam < 2; ++fam) {
            std::vector<size_t> idx;
            for (size_t i = 0; i < lines.size(); ++i)
                if (lines[i].family == fam) idx.push_back(i);
            // Spread-out order: halves, quarters ...
            std::vector<size_t> order;
            std::vector<char> taken(idx.size(), 0);
            for (size_t step = std::max<size_t>(1, idx.size()); step >= 1; step /= 2) {
                for (size_t i = 0; i < idx.size(); i += step)
                    if (!taken[i]) taken[i] = 1, order.push_back(idx[i]);
                if (step == 1) break;
            }
            Hash3 hash(keep);
            for (size_t o = 0; o < order.size(); ++o) {
                const UvLine& l = lines[order[o]];
                UvLine cur;
                cur.family = fam;
                std::vector<UvLine> pieces;
                for (size_t k = 0; k < l.uv.size(); ++k) {
                    if (hash.near(l.p[int(k)], keep)) {
                        if (cur.p.Count() >= 2) pieces.push_back(cur);
                        cur = UvLine();
                        cur.family = fam;
                        continue;
                    }
                    cur.uv.push_back(l.uv[k]);
                    cur.p.Append(l.p[int(k)]);
                    cur.n.push_back(l.n[k]);
                }
                if (cur.p.Count() >= 2) pieces.push_back(cur);
                for (UvLine& p : pieces) {
                    if (p.p.Length() < keep) continue;
                    out.push_back(p);
                }
                for (const UvLine& p : pieces)
                    for (int k = 0; k < p.p.Count(); ++k) hash.add(p.p[k]);
            }
        }
        return out;
    }

    struct Hash3 {
        double cell;
        std::unordered_map<long long, std::vector<ON_3dPoint>> cells;
        explicit Hash3(double c) : cell(std::max(c, 1e-12)) {}
        static long long key(long long x, long long y, long long z) { return ((x & 0x1FFFFF) << 42) | ((y & 0x1FFFFF) << 21) | (z & 0x1FFFFF); }
        void add(const ON_3dPoint& p) { cells[key(llf(p.x), llf(p.y), llf(p.z))].push_back(p); }
        long long llf(double v) const { return std::llround(std::floor(v / cell)); }
        bool near(const ON_3dPoint& p, double d) const
        {
            const long long x = llf(p.x), y = llf(p.y), z = llf(p.z);
            for (long long i = -1; i <= 1; ++i)
                for (long long j = -1; j <= 1; ++j)
                    for (long long k = -1; k <= 1; ++k) {
                        const auto it = cells.find(key(x + i, y + j, z + k));
                        if (it == cells.end()) continue;
                        for (const ON_3dPoint& q : it->second)
                            if (q.DistanceTo(p) < d) return true;
                    }
            return false;
        }
    };

    // Card 52F: lines that run back over a line already kept, cut out there. On a closed surface a line can come round
    // and be traced again from another seed (a sphere's geodesics are great circles: each crosses the seed ring twice, so
    // each was drawn twice), or two lines can end in one pole along the same last step. A stretch within a tenth of the
    // spacing of a kept line for at least `run` is dropped; crossings (a short stretch near) stay.
    static std::vector<std::pair<int, UvLine>> dropRetraced(const std::vector<std::pair<int, UvLine>>& lines, double spacing, double run)
    {
        const double near = 0.1 * spacing;
        // Kept lines' points, at most a fifth of `near` apart (a line's own points may be further apart).
        Hash3 hash(near);
        auto addLine = [&](const UvLine& l) {
            for (int k = 0; k < l.p.Count(); ++k) {
                hash.add(l.p[k]);
                if (k + 1 < l.p.Count()) {
                    const double d = l.p[k].DistanceTo(l.p[k + 1]);
                    const int n = int(std::ceil(d / (0.2 * near)));
                    for (int i = 1; i < n; ++i) hash.add(l.p[k] + (double(i) / n) * (l.p[k + 1] - l.p[k]));
                }
            }
        };
        auto isNear = [&](const ON_3dPoint& p) { return hash.near(p, near); };
        std::vector<std::pair<int, UvLine>> out;
        for (const auto& [fi, l] : lines) {
            const int n = l.p.Count();
            // A step is near when both its ends and its middle are.
            std::vector<char> nearStep(size_t(std::max(0, n - 1)), 0);
            for (int k = 0; k + 1 < n; ++k) nearStep[size_t(k)] = isNear(l.p[k]) && isNear(l.p[k + 1]) && isNear(0.5 * (l.p[k] + l.p[k + 1]));
            std::vector<char> drop(nearStep.size(), 0);
            for (size_t k = 0; k < nearStep.size();) {
                if (!nearStep[k]) {
                    ++k;
                    continue;
                }
                size_t e = k;
                double len = 0;
                while (e < nearStep.size() && nearStep[e]) len += l.p[int(e)].DistanceTo(l.p[int(e) + 1]), ++e;
                if (len >= run)
                    for (size_t i = k; i < e; ++i) drop[i] = 1;
                k = e;
            }
            std::vector<UvLine> pieces;
            UvLine cur;
            cur.family = l.family;
            auto flush = [&] {
                if (cur.p.Count() >= 2) pieces.push_back(cur);
                cur = UvLine();
                cur.family = l.family;
            };
            for (int k = 0; k < n; ++k) {
                if (k > 0 && drop[size_t(k - 1)]) flush();
                cur.uv.push_back(l.uv[size_t(k)]);
                cur.p.Append(l.p[k]);
                cur.n.push_back(l.n[size_t(k)]);
            }
            flush();
            for (UvLine& p : pieces) {
                if (p.p.Length() < 0.5 * spacing && pieces.size() > 1) continue;  // a scrap left between dropped stretches
                addLine(p);
                out.push_back({fi, std::move(p)});
            }
        }
        return out;
    }

    // Lines of every face into the network (each face its own group; (u, v) scaled to roughly square).
    // Lines of faces as network lines in the faces' scaled (u, v); a line crossing a closed surface's seam is cut there
    // (its (u, v) jumps across the whole domain).
    std::vector<NetLine> netLines(const std::vector<std::pair<int, UvLine>>& lines) const
    {
        std::vector<NetLine> net;
        for (const auto& [fi, l] : lines) {
            const Faces::F& F = nurbs.faces[size_t(fi)];
            const ON_Surface& s = *F.b->m_F[F.fi].SurfaceOf();
            const double Lu = s.Domain(0).Length(), Lv = s.Domain(1).Length();
            NetLine nl;
            nl.family = l.family;
            nl.group = fi;
            for (size_t i = 0; i < l.uv.size(); ++i) {
                if (i && (std::fabs(l.uv[i].x - l.uv[i - 1].x) > 0.5 * Lu || std::fabs(l.uv[i].y - l.uv[i - 1].y) > 0.5 * Lv)) {
                    if (nl.q.size() >= 2) net.push_back(nl);
                    nl.q.clear();
                    nl.p.Empty();
                }
                nl.q.push_back(ON_2dPoint(l.uv[i].x * F.su, l.uv[i].y * F.sv));
                nl.p.Append(l.p[int(i)]);
            }
            if (nl.q.size() >= 2) net.push_back(std::move(nl));
        }
        return net;
    }
    void network(const std::vector<std::pair<int, UvLine>>& lines, double spacing) { takeCount(structure::network(netLines(lines), spacing)); }
    void takeCount(const NetCount& c)
    {
        R.nodes.insert(R.nodes.end(), c.nodes.begin(), c.nodes.end());
        R.panels += c.panels;
        R.nonPlanar += c.nonPlanar;
        R.maxWarp = std::max(R.maxWarp, c.maxWarp);
        R.panelWarps.insert(R.panelWarps.end(), c.warps.begin(), c.warps.end());
    }

    void addUvLines(const std::vector<std::pair<int, UvLine>>& lines, Role role, const RoleSize& rs, const std::string& what, int onlyFamily = -1)
    {
        for (const auto& [fi, l] : lines) {
            if (onlyFamily >= 0 && l.family != onlyFamily) continue;
            Member m = member(l.p, role, rs, what);
            m.up = l.n;
            add(std::move(m));
        }
    }

    bool needNurbs(const char* what)
    {
        if (!nurbs.faces.empty()) return true;
        note(std::string("The form has no NURBS surface to lay ") + what + " on (a mesh): triangles are used instead.",
             std::string("形体没有可以铺") + what + "的 NURBS 曲面（是网格）：改用三角网。");
        return false;
    }

    // ---- grid sources

    void triangles(double spacing, const RoleSize& rs, const std::string& what)
    {
        // Even triangles over the form (all kinds of form), their edges chained into lines that run on as straight as
        // they can.
        double area = 0;
        for (const auto& t : upper.t)
            area += ON_CrossProduct(upper.p[size_t(t[1])] - upper.p[size_t(t[0])], upper.p[size_t(t[2])] - upper.p[size_t(t[0])]).Length() / 2;
        double L = spacing;
        const double est = area / (0.433 * L * L);
        if (est > 12000) {
            L *= std::sqrt(est / 12000);
            note("The grid was made coarser (members about " + fmtLen(L) + ") to keep it under 12000 nodes.",
                 "网格调粗了（杆件约 " + fmtLen(L) + "），不超过 12000 个节点。");
        }
        const ON_Mesh base = upper.mesh();
        IsoRemeshSettings is;
        is.length = L;
        is.rounds = 5;
        is.featureAngle = 35;
        const TriangleTree* ref = upperTree.get();
        is.project = [ref, L](const ON_3dPoint& p) {
            const auto n = ref->nearest(p, 4 * L);
            return n.triangle >= 0 ? n.point : p;
        };
        ON_Mesh even = isotropicRemesh(base, is);
        if (even.m_F.Count() == 0) even = base;
        FormMesh em;
        addMeshTo(em, even);
        weldForm(em, size * 1e-7);
        trianglesFromMesh(em, rs, what, Role::Primary);
    }

    void trianglesFromMesh(const FormMesh& em, const RoleSize& rs, const std::string& what, Role role)
    {
        std::map<long long, int> edges;
        for (const auto& t : em.t)
            for (int k = 0; k < 3; ++k) ++edges[edgeKey(t[size_t(k)], t[size_t((k + 1) % 3)])];
        std::vector<std::vector<int>> nb(em.p.size());
        for (const auto& [k, c] : edges) {
            const int a = int(k >> 32), b = int(k & 0xffffffff);
            nb[size_t(a)].push_back(b);
            nb[size_t(b)].push_back(a);
        }
        std::set<long long> used;
        for (const auto& [k, c] : edges) {
            if (used.count(k)) continue;
            used.insert(k);
            int a = int(k >> 32), b = int(k & 0xffffffff);
            std::vector<int> chain{a, b};
            for (int dir = 0; dir < 2; ++dir) {
                for (;;) {
                    const int last = dir == 0 ? chain.back() : chain.front();
                    const int prev = dir == 0 ? chain[chain.size() - 2] : chain[1];
                    ON_3dVector d = em.p[size_t(last)] - em.p[size_t(prev)];
                    d.Unitize();
                    int best = -1;
                    double bestDot = std::cos(30 * ON_PI / 180);
                    for (int c2 : nb[size_t(last)]) {
                        if (used.count(edgeKey(last, c2))) continue;
                        ON_3dVector e = em.p[size_t(c2)] - em.p[size_t(last)];
                        if (!e.Unitize()) continue;
                        if (e * d > bestDot) bestDot = e * d, best = c2;
                    }
                    if (best < 0) break;
                    used.insert(edgeKey(last, best));
                    if (dir == 0) chain.push_back(best);
                    else chain.insert(chain.begin(), best);
                }
            }
            ON_Polyline pl;
            for (int v : chain) pl.Append(em.p[size_t(v)]);
            Member m = member(pl, role, rs, what);
            for (int v : chain) m.up.push_back(normalNear(em.p[size_t(v)]));
            add(std::move(m));
        }
        for (const ON_3dPoint& p : em.p) R.nodes.push_back(p);
        R.panels += int(em.t.size());
        const int base = int(R.triPoints.size());
        R.triPoints.insert(R.triPoints.end(), em.p.begin(), em.p.end());
        for (const auto& t : em.t) R.triangles.push_back({base + t[0], base + t[1], base + t[2]});
    }

    void quads(double spacing, const RoleSize& rs, const std::string& what)
    {
        if (!needNurbs("even quads")) return triangles(spacing, rs, what);
        std::vector<std::pair<int, UvLine>> all;
        for (int fi = 0; fi < int(nurbs.faces.size()); ++fi)
            for (UvLine& l : thin(isoLines(nurbs.faces[size_t(fi)], spacing), 0.45 * spacing)) all.push_back({fi, std::move(l)});
        addUvLines(all, Role::Primary, rs, what);
        network(all, spacing);
    }

    void curvature(double spacing, const RoleSize& rs, const std::string& what, int families = 3, const RoleSize* second = nullptr,
                   double secondSpacing = 0, const std::string& secondWhat = {})
    {
        if (!needNurbs("principal curvature lines")) return triangles(spacing, rs, what);
        std::vector<std::pair<int, UvLine>> all;
        int umbilicFaces = 0;
        for (int fi = 0; fi < int(nurbs.faces.size()); ++fi) {
            const Faces::F& F = nurbs.faces[size_t(fi)];
            const ON_BrepFace& face = F.b->m_F[F.fi];
            for (int pass = 0; pass < 2; ++pass) {
                const int fams = pass == 0 ? (second ? 1 : families) : 2;
                if (pass == 1 && !second) break;
                CurvatureLineOptions o;
                o.spacing = pass == 0 ? spacing : secondSpacing;
                o.families = fams;
                o.maxLines = 400;
                if (!F.b->FaceIsSurface(F.fi)) o.inside = [&face](double u, double v) { return insideTrims(face, u, v); };
                CurvatureLinesResult cr = curvatureLines(*face.SurfaceOf(), o);
                if (cr.umbilicSurface) {
                    if (pass == 0) ++umbilicFaces;
                    // Isoparametric lines instead, thinned where they crowd (a dome's top). Ribs (one family, then the
                    // other) take the lines along v as ribs (a surface of revolution's meridians), along u as secondary.
                    const int isoFams = second ? (pass == 0 ? 2 : 1) : fams;
                    std::vector<UvLine> iso = thin(isoLines(F, o.spacing, isoFams), 0.45 * o.spacing);
                    for (UvLine& l : iso) {
                        if (second) l.family = pass;
                        all.push_back({fi, std::move(l)});
                    }
                    continue;
                }
                for (CurvatureLine& cl : cr.lines) {
                    UvLine l;
                    l.uv = cl.uv;
                    l.p = cl.points;
                    for (ON_3dVector n : cl.normals) l.n.push_back(F.flip * n);
                    l.family = cl.family;
                    all.push_back({fi, std::move(l)});
                }
                if (pass == 0)
                    for (const UmbilicPoint& u : cr.umbilics)
                        if (!u.flat) R.umbilics.push_back(u);
            }
        }
        if (umbilicFaces) {
            note(umbilicFaces == int(nurbs.faces.size())
                     ? "The form bends alike in every direction (umbilic, like a sphere), so it has no principal curvature lines: its "
                       "isoparametric lines are used (meridians and parallels on a surface of revolution), cut back where they crowd."
                     : std::to_string(umbilicFaces) + " face(s) bend alike every way: isoparametric lines there.",
                 umbilicFaces == int(nurbs.faces.size()) ? "形体各方向弯得一样（脐点，像球面），没有主曲率线：改用等参线（旋转面上是经线和纬线），挤在一起的地方截短。"
                                                         : std::to_string(umbilicFaces) + " 个面各方向弯得一样：那里用等参线。");
        }
        if (second) {
            addUvLines(all, Role::Primary, rs, what, 0);
            addUvLines(all, Role::Secondary, *second, secondWhat, 1);
        } else
            addUvLines(all, Role::Primary, rs, what);
        network(all, std::max(spacing, secondSpacing));
        // Round an umbilic: triangles instead of the wandering lines.
        for (const UmbilicPoint& u : R.umbilics) {
            FormMesh patch;
            const double r = u.radius;
            std::vector<std::array<int, 3>> kept;
            for (const auto& t : upper.t) {
                const ON_3dPoint c = (upper.p[size_t(t[0])] + upper.p[size_t(t[1])] + upper.p[size_t(t[2])]) / 3;
                if (c.DistanceTo(u.at) < r) kept.push_back(t);
            }
            if (kept.empty()) continue;
            patch.p = upper.p;
            patch.t = kept;
            weldForm(patch, size * 1e-7);
            // Even triangles at the spacing in the patch.
            IsoRemeshSettings is;
            is.length = spacing;
            is.rounds = 4;
            const TriangleTree* ref = upperTree.get();
            is.project = [ref, spacing](const ON_3dPoint& p) {
                const auto n = ref->nearest(p, 4 * spacing);
                return n.triangle >= 0 ? n.point : p;
            };
            ON_Mesh even = isotropicRemesh(patch.mesh(), is);
            if (even.m_F.Count() == 0) continue;
            FormMesh em;
            addMeshTo(em, even);
            weldForm(em, size * 1e-7);
            const size_t before = R.members.size();
            trianglesFromMesh(em, rs, "triangles round an umbilic", Role::Primary);
            (void)before;
        }
        if (!R.umbilics.empty())
            note(std::to_string(R.umbilics.size()) + " umbilic point(s) (the form bends alike every way there): the curvature lines stop round them and "
                     "the patch is triangulated.",
                 std::to_string(R.umbilics.size()) + " 个脐点（那里各方向弯得一样）：主曲率线在周围停下，那一块换成三角网。");
    }

    void geodesics(double spacing, const RoleSize& rs, const std::string& what)
    {
        if (!needNurbs("geodesics")) return triangles(spacing, rs, what);
        std::vector<std::pair<int, UvLine>> all;
        for (int fi = 0; fi < int(nurbs.faces.size()); ++fi) {
            const Faces::F& F = nurbs.faces[size_t(fi)];
            const ON_BrepFace& face = F.b->m_F[F.fi];
            const ON_Surface& s = *face.SurfaceOf();
            const bool trimmed = !F.b->FaceIsSurface(F.fi);
            const int dir = isoLength(s, 0) >= isoLength(s, 1) ? 0 : 1;  // seeds along the longer middle line
            const ON_Interval other = s.Domain(1 - dir);
            const std::vector<double> ts = evenParams(s, dir, spacing * std::sqrt(2.0));
            const ON_Interval du = s.Domain(0), dv = s.Domain(1);
            const bool closedU = s.IsClosed(0), closedV = s.IsClosed(1);
            const double h = spacing / 6;
            const int maxSteps = int(4 * size / h);
            for (double t : ts) {
                const double u0 = dir == 0 ? t : other.Mid(), v0 = dir == 0 ? other.Mid() : t;
                if (trimmed && !insideTrims(face, u0, v0)) continue;
                ON_3dPoint p0;
                ON_3dVector su, sv;
                if (!s.Ev1Der(u0, v0, p0, su, sv)) continue;
                ON_3dVector n0 = ON_CrossProduct(su, sv);
                if (!n0.Unitize()) continue;
                ON_3dVector along = dir == 0 ? su : sv;
                along.Unitize();
                for (int fam = 0; fam < 2; ++fam) {
                    ON_Xform rot;
                    rot.Rotation((fam == 0 ? 1 : -1) * ON_PI / 4, n0, p0);
                    ON_3dVector t0 = rot * along;
                    t0.Unitize();
                    std::vector<ON_2dPoint> halves[2];
                    for (int side = 0; side < 2; ++side) {
                        double u = u0, v = v0;
                        ON_3dVector dirv = side == 0 ? t0 : -t0;
                        for (int i = 0; i < maxSteps; ++i) {
                            ON_3dPoint p;
                            ON_3dVector a, b;
                            if (!s.Ev1Der(u, v, p, a, b)) break;
                            ON_3dVector n = ON_CrossProduct(a, b);
                            if (!n.Unitize()) break;
                            dirv = dirv - (dirv * n) * n;
                            if (!dirv.Unitize()) break;
                            const double E = a * a, Fm = a * b, G = b * b, det = E * G - Fm * Fm;
                            if (!(std::fabs(det) > 1e-300)) break;
                            const double x = dirv * a, y = dirv * b;
                            double nu = u + h * (x * G - y * Fm) / det, nv = v + h * (y * E - x * Fm) / det;
                            if (closedU) {
                                while (nu < du.Min()) nu += du.Length();
                                while (nu > du.Max()) nu -= du.Length();
                            }
                            if (closedV) {
                                while (nv < dv.Min()) nv += dv.Length();
                                while (nv > dv.Max()) nv -= dv.Length();
                            }
                            if (nu < du.Min() || nu > du.Max() || nv < dv.Min() || nv > dv.Max()) break;
                            if (trimmed && !insideTrims(face, nu, nv)) break;
                            u = nu, v = nv;
                            halves[side].push_back(ON_2dPoint(u, v));
                        }
                    }
                    UvLine l;
                    l.family = fam;
                    std::vector<ON_2dPoint> uv(halves[1].rbegin(), halves[1].rend());
                    uv.push_back(ON_2dPoint(u0, v0));
                    uv.insert(uv.end(), halves[0].begin(), halves[0].end());
                    for (const ON_2dPoint& q : uv) {
                        const ON_3dPoint p = s.PointAt(q.x, q.y);
                        if (l.p.Count() && l.p[l.p.Count() - 1].DistanceTo(p) < tol) continue;
                        l.uv.push_back(q);
                        l.p.Append(p);
                        l.n.push_back(F.flip * s.NormalAt(q.x, q.y));
                    }
                    if (l.p.Count() >= 2 && l.p.Length() > spacing) all.push_back({fi, std::move(l)});
                }
            }
        }
        all = dropRetraced(all, spacing, spacing);  // card 52F: a closed form's geodesics come round again
        addUvLines(all, Role::Primary, rs, what);
        network(all, spacing);
    }

    // Vertical slices both ways (axis 0: planes x = c; 1: y = c) on the upper form, as plan lines for the network.
    std::vector<NetLine> slices(int axis, double spacing, int family, std::vector<ON_Polyline>* outLines)
    {
        const ON_BoundingBox b = planBox();
        const double lo = axis == 0 ? b.m_min.x : b.m_min.y, hi = axis == 0 ? b.m_max.x : b.m_max.y;
        std::vector<NetLine> net;
        for (double c : stations(lo, hi, spacing, std::min(0.5 * spacing, 0.02 * (hi - lo)))) {
            for (const ON_Polyline& pl : slice(axis, c, upper)) {
                if (outLines) outLines->push_back(pl);
                NetLine nl;
                for (int i = 0; i < pl.Count(); ++i) nl.q.push_back(ON_2dPoint(pl[i].x, pl[i].y));
                nl.p = pl;
                nl.family = family;
                net.push_back(std::move(nl));
            }
        }
        return net;
    }

    void waffle(double spacing, const RoleSize& rs, double plateMm)
    {
        std::vector<ON_Polyline> a, b;
        std::vector<NetLine> net = slices(0, spacing, 0, &a);
        std::vector<NetLine> nb = slices(1, spacing, 1, &b);
        net.insert(net.end(), nb.begin(), nb.end());
        const double t = mmToUnits(plateMm);
        for (const auto* set : {&a, &b})
            for (const ON_Polyline& pl : *set) {
                Member m = member(pl, Role::Primary, rs, "rib (slotted plate)");
                m.width = t;
                add(std::move(m));
            }
        takeCount(structure::network(net, spacing));
    }

    void arches(double spacing, double purlinSpacing, const RoleSize& arch, const RoleSize& purlin, const std::string& archWhat)
    {
        const int ax = spanAxis();  // arches lie in planes across the span axis... the planes are perpendicular to the long side
        // Arches span the short way: they lie in planes x = c when the short side is along y (ax == 1 means y is short?).
        // spanAxis() is the axis the structure spans along; arches lie in planes perpendicular to the other axis.
        const int planeAxis = ax == 0 ? 1 : 0;
        std::vector<ON_Polyline> archLines, purlins;
        std::vector<NetLine> net = slices(planeAxis, spacing, 0, &archLines);
        std::vector<NetLine> np = slices(1 - planeAxis, purlinSpacing, 1, &purlins);
        net.insert(net.end(), np.begin(), np.end());
        for (const ON_Polyline& pl : archLines) add(member(pl, Role::Primary, arch, archWhat));
        for (const ON_Polyline& pl : purlins) add(member(pl, Role::Secondary, purlin, "purlin"));
        takeCount(structure::network(net, purlinSpacing));
        // Their feet on the ground: piers.
        archFeet.clear();
        for (const ON_Polyline& pl : archLines)
            for (const ON_3dPoint& e : {pl[0], pl[pl.Count() - 1]})
                if (e.z - groundZ < 0.05 * size) archFeet.push_back(e);
        for (const ON_Polyline& pl : archLines) R.nodes.push_back(pl[0]), R.nodes.push_back(pl[pl.Count() - 1]);
    }
    std::vector<ON_3dPoint> archFeet;

    // A planar truss along a top chord: bottom chord `depth` below, verticals and alternating diagonals.
    void truss(const ON_Polyline& top0, double depth, const RoleSize& chord, const RoleSize& web, Role role, const std::string& what, bool hangDown = true)
    {
        const ON_Polyline top = resample(top0, std::max(depth, tol * 10));
        ON_Polyline bot;
        for (int i = 0; i < top.Count(); ++i) bot.Append(top[i] - (hangDown ? depth : -depth) * ON_3dVector::ZAxis);
        // Where the bottom chord would go under the ground the truss gets shallower.
        for (int i = 0; i < bot.Count(); ++i)
            if (bot[i].z < groundZ + 0.2 * depth) bot[i].z = std::min(top[i].z, groundZ + 0.2 * depth);
        Member tc = member(top, role, chord, what + " top chord");
        Member bc = member(bot, role, chord, what + " bottom chord");
        add(tc);
        add(bc);
        for (int i = 0; i < top.Count(); ++i) {
            if (top[i].DistanceTo(bot[i]) > tol) {
                ON_Polyline v;
                v.Append(top[i]);
                v.Append(bot[i]);
                add(member(v, role, web, what + " post"));
            }
            if (i + 1 < top.Count()) {
                ON_Polyline d;
                d.Append(i % 2 ? top[i] : bot[i]);
                d.Append(i % 2 ? bot[i + 1] : top[i + 1]);
                add(member(d, role, web, what + " diagonal"));
            }
            R.nodes.push_back(top[i]);
            R.nodes.push_back(bot[i]);
        }
    }

    void column(const ON_3dPoint& top, const RoleSize& rs, const std::string& what = "column")
    {
        if (top.z - groundZ < 0.3 * mToUnits(1)) return;
        ON_Polyline c;
        c.Append(ON_3dPoint(top.x, top.y, groundZ));
        c.Append(top);
        add(member(c, Role::Support, rs, what));
    }

    void trusses(double spacing, double purlinSpacing, double depth, const RoleSize& chord, const RoleSize& web, const RoleSize& purlin,
                 const RoleSize& col)
    {
        const int ax = spanAxis();
        const int planeAxis = ax == 0 ? 1 : 0;
        std::vector<ON_Polyline> tops, purlins;
        std::vector<NetLine> net = slices(planeAxis, spacing, 0, &tops);
        std::vector<NetLine> np = slices(1 - planeAxis, purlinSpacing, 1, &purlins);
        net.insert(net.end(), np.begin(), np.end());
        const NetCount c = structure::network(net, purlinSpacing);
        R.panels += c.panels, R.nonPlanar += c.nonPlanar, R.maxWarp = std::max(R.maxWarp, c.maxWarp);
        R.panelWarps.insert(R.panelWarps.end(), c.warps.begin(), c.warps.end());
        for (const ON_Polyline& pl : tops) {
            truss(pl, depth, chord, web, Role::Primary, "truss");
            for (const ON_3dPoint& e : {pl[0], pl[pl.Count() - 1]}) column(e - depth * ON_3dVector::ZAxis, col);
        }
        for (const ON_Polyline& pl : purlins) add(member(pl, Role::Secondary, purlin, "purlin"));
    }

    // Equal (u, v) grid of a face, with the points inside the trims.
    struct Grid2 {
        int nu = 0, nv = 0;
        std::vector<ON_3dPoint> p;
        std::vector<ON_3dVector> n;
        std::vector<ON_2dPoint> uv;
        std::vector<char> in;
        int at(int i, int j) const { return i * (nv + 1) + j; }
    };
    Grid2 grid2(const Faces::F& F, const std::vector<double>& us, const std::vector<double>& vs)
    {
        const ON_BrepFace& face = F.b->m_F[F.fi];
        const ON_Surface& s = *face.SurfaceOf();
        const bool trimmed = !F.b->FaceIsSurface(F.fi);
        Grid2 g;
        g.nu = int(us.size()) - 1, g.nv = int(vs.size()) - 1;
        for (double u : us)
            for (double v : vs) {
                g.p.push_back(s.PointAt(u, v));
                g.n.push_back(F.flip * s.NormalAt(u, v));
                g.uv.push_back(ON_2dPoint(u, v));
                g.in.push_back(!trimmed || insideTrims(face, u, v));
            }
        return g;
    }

    void spaceFrame(double module, double depth, const RoleSize& chord, const RoleSize& web)
    {
        if (!needNurbs("a space frame")) return triangles(module, chord, "grid member");
        for (const Faces::F& F : nurbs.faces) {
            const ON_Surface& s = *F.b->m_F[F.fi].SurfaceOf();
            {
                // A roof structure: walls are left out.
                ON_3dVector n = F.flip * s.NormalAt(s.Domain(0).Mid(), s.Domain(1).Mid());
                if (std::fabs(n.z) < 0.3) continue;
            }
            const Grid2 g = grid2(F, evenParams(s, 0, module), evenParams(s, 1, module));
            // Top layer: rows and columns.
            for (int dir = 0; dir < 2; ++dir) {
                const int na = dir == 0 ? g.nv : g.nu, nb = dir == 0 ? g.nu : g.nv;
                for (int a = 0; a <= na; ++a) {
                    ON_Polyline pl;
                    std::vector<ON_3dVector> up;
                    auto flush = [&] {
                        if (pl.Count() >= 2) {
                            Member m = member(pl, Role::Primary, chord, "top chord");
                            m.up = up;
                            add(std::move(m));
                        }
                        pl.Empty();
                        up.clear();
                    };
                    for (int b = 0; b <= nb; ++b) {
                        const int k = dir == 0 ? g.at(b, a) : g.at(a, b);
                        if (!g.in[size_t(k)]) {
                            flush();
                            continue;
                        }
                        pl.Append(g.p[size_t(k)]);
                        up.push_back(g.n[size_t(k)]);
                    }
                    flush();
                }
            }
            // Bottom layer at the cell centres, `depth` under the top; diagonals up to the cell's corners.
            std::vector<int> cellNode(size_t(g.nu * g.nv), -1);
            std::vector<ON_3dPoint> bottom;
            for (int i = 0; i < g.nu; ++i)
                for (int j = 0; j < g.nv; ++j) {
                    const int c[4] = {g.at(i, j), g.at(i + 1, j), g.at(i + 1, j + 1), g.at(i, j + 1)};
                    bool ok = true;
                    ON_3dPoint m(0, 0, 0);
                    ON_3dVector n(0, 0, 0);
                    std::vector<ON_3dPoint> corners;
                    for (int k : c) {
                        ok = ok && g.in[size_t(k)];
                        m += g.p[size_t(k)];
                        n += g.n[size_t(k)];
                        corners.push_back(g.p[size_t(k)]);
                    }
                    if (!ok) continue;
                    countPanel(nodeCountHelper, corners);
                    n.Unitize();
                    const ON_3dPoint b = m / 4 - depth * n;
                    cellNode[size_t(i * g.nv + j)] = int(bottom.size());
                    bottom.push_back(b);
                    for (int k : c) {
                        ON_Polyline d;
                        d.Append(b);
                        d.Append(g.p[size_t(k)]);
                        add(member(d, Role::Secondary, web, "diagonal"));
                    }
                }
            for (int i = 0; i < g.nu; ++i)
                for (int j = 0; j < g.nv; ++j) {
                    const int a = cellNode[size_t(i * g.nv + j)];
                    if (a < 0) continue;
                    for (const auto& [di, dj] : {std::pair<int, int>{1, 0}, {0, 1}}) {
                        if (i + di >= g.nu || j + dj >= g.nv) continue;
                        const int b = cellNode[size_t((i + di) * g.nv + j + dj)];
                        if (b < 0) continue;
                        ON_Polyline pl;
                        pl.Append(bottom[size_t(a)]);
                        pl.Append(bottom[size_t(b)]);
                        add(member(pl, Role::Primary, chord, "bottom chord"));
                    }
                }
            for (size_t k = 0; k < g.p.size(); ++k)
                if (g.in[k]) R.nodes.push_back(g.p[k]);
            R.nodes.insert(R.nodes.end(), bottom.begin(), bottom.end());
        }
        R.panels += nodeCountHelper.panels;
        R.nonPlanar += nodeCountHelper.nonPlanar;
        R.maxWarp = std::max(R.maxWarp, nodeCountHelper.maxWarp);
        R.panelWarps.insert(R.panelWarps.end(), nodeCountHelper.warps.begin(), nodeCountHelper.warps.end());
        nodeCountHelper = {};
    }
    NetCount nodeCountHelper;

    void diagrid(double module, double angleDeg, double storeyH, const RoleSize& diag, const RoleSize& ring)
    {
        if (!needNurbs("a diagrid")) return triangles(module / 4, diag, "grid member");
        std::vector<std::pair<int, UvLine>> all;
        const double tanA = std::tan(std::clamp(angleDeg, 30.0, 85.0) * ON_PI / 180);
        int used = 0;
        for (int fi = 0; fi < int(nurbs.faces.size()); ++fi) {
            const Faces::F& F = nurbs.faces[size_t(fi)];
            const ON_BrepFace& face = F.b->m_F[F.fi];
            const ON_Surface& s = *face.SurfaceOf();
            // Which way is up: the direction whose middle line climbs more.
            const ON_Interval d0 = s.Domain(0), d1 = s.Domain(1);
            const double rise0 = std::fabs(s.PointAt(d0.Max(), d1.Mid()).z - s.PointAt(d0.Min(), d1.Mid()).z);
            const double rise1 = std::fabs(s.PointAt(d0.Mid(), d1.Max()).z - s.PointAt(d0.Mid(), d1.Min()).z);
            const int up = rise1 >= rise0 ? 1 : 0;
            const double riseLen = isoLength(s, up), aroundLen = isoLength(s, 1 - up);
            if (std::max(rise0, rise1) < 0.25 * riseLen) continue;  // a lid or a floor: not a wall
            ++used;
            const int nUp = std::max(1, int(std::lround(riseLen / module)));
            const double cellUp = riseLen / nUp;
            const bool closedAround = s.IsClosed(1 - up);
            int nAround = std::max(2, int(std::lround(aroundLen / (cellUp / tanA))));
            if (closedAround && nAround % 2) ++nAround;
            std::vector<double> ua = evenParams(s, 1 - up, aroundLen / nAround), uu = evenParams(s, up, cellUp);
            nAround = int(ua.size()) - 1;
            const std::vector<double>& us = up == 0 ? uu : ua;
            const std::vector<double>& vs = up == 0 ? ua : uu;
            const Grid2 g = grid2(F, us, vs);
            auto node = [&](int a, int h) -> int {  // a: around index, h: up index
                if (closedAround) a = ((a % nAround) + nAround) % nAround;
                if (a < 0 || a > nAround || h < 0 || h > nUp) return -1;
                const int k = up == 0 ? g.at(h, a) : g.at(a, h);
                return g.in[size_t(k)] ? k : -1;
            };
            // Diagonals: from every node with (a + h) even that has no node before it along the line.
            for (int fam = 0; fam < 2; ++fam) {
                const int da = fam == 0 ? 1 : -1;
                std::set<std::pair<int, int>> started;
                for (int h = 0; h <= nUp; ++h)
                    for (int a = 0; a <= nAround; ++a) {
                        if ((a + h) % 2 || node(a, h) < 0) continue;
                        const int pa = closedAround ? (((a - da) % nAround) + nAround) % nAround : a - da;
                        if (h > 0 && node(pa, h - 1) >= 0) continue;  // not a start
                        UvLine l;
                        l.family = fam;
                        int ca = a, ch = h;
                        for (int k = node(ca, ch); k >= 0;) {
                            l.uv.push_back(g.uv[size_t(k)]);
                            l.p.Append(g.p[size_t(k)]);
                            l.n.push_back(g.n[size_t(k)]);
                            ca += da, ch += 1;
                            k = node(ca, ch);
                            if (int(l.uv.size()) > nUp + 2) break;
                        }
                        if (l.p.Count() >= 2) all.push_back({fi, std::move(l)});
                    }
            }
            // Rings at every storey (secondary) and the node rows (they are storeys too).
            const ON_Interval ud = s.Domain(up);
            const int storeys = std::max(1, int(std::lround((s.PointAt(up == 0 ? ud.Max() : d0.Mid(), up == 0 ? d1.Mid() : ud.Max()).z -
                                                             s.PointAt(up == 0 ? ud.Min() : d0.Mid(), up == 0 ? d1.Mid() : ud.Min()).z) /
                                                            storeyH)));
            const int n = std::max(16, nAround * 4);
            for (int k = 0; k <= storeys; ++k) {
                const double t = ud.ParameterAt(double(k) / storeys);
                UvLine l;
                l.family = 2;
                const ON_Interval ad = s.Domain(1 - up);
                for (int i = 0; i <= n; ++i) {
                    const double a = ad.ParameterAt(double(i) / n);
                    const double u = up == 0 ? t : a, v = up == 0 ? a : t;
                    if (!F.b->FaceIsSurface(F.fi) && !insideTrims(face, u, v)) continue;
                    l.uv.push_back(ON_2dPoint(u, v));
                    l.p.Append(s.PointAt(u, v));
                    l.n.push_back(F.flip * s.NormalAt(u, v));
                }
                if (l.p.Count() >= 2) all.push_back({fi, std::move(l)});
            }
        }
        if (!used) {
            note("The form has no wall-like faces for a diagrid: triangles a quarter of the module instead.", "形体没有像墙的面可以做斜交网格：改用模数四分之一的三角网。");
            return triangles(module / 4, diag, "grid member");
        }
        all = dropRetraced(all, module, 0.5 * module);  // card 52F: at a pole both families end along one step
        addUvLines(all, Role::Primary, diag, "diagonal", 0);
        addUvLines(all, Role::Primary, diag, "diagonal", 1);
        addUvLines(all, Role::Secondary, ring, "ring beam", 2);
        // Nodes: the diagonals' crossings; panels: the cells between diagonals and rings.
        takeCount(structure::network(netLines(all), module, true));
    }

    // ---- shells
    void shell(double thicknessMm)
    {
        const double t = mmToUnits(thicknessMm);
        R.shellThickness = t;
        if (!rq.shell) return;
        bool any = false;
        for (const auto& b : nurbs.breps) {
            std::string why;
            std::unique_ptr<ON_Brep> solid;
            if (b->IsSolid()) {
                // A closed form: hollowed from inside, its faces on the ground taken away.
                std::vector<int> open;
                for (int fi = 0; fi < b->m_F.Count(); ++fi)
                    if (b->m_F[fi].BoundingBox().m_max.z - groundZ < std::max(size * 0.002, tol)) open.push_back(fi);
                MoveFacesResult mr = shellCurved(*b, open, t, tol);
                if (mr.brep) solid = std::move(mr.brep);
            } else {
                // An open roof: thickened down (under its upper side).
                const ON_BrepFace& f0 = b->m_F[0];
                const ON_Surface* s = f0.SurfaceOf();
                ON_3dVector n = s->NormalAt(s->Domain(0).Mid(), s->Domain(1).Mid());
                if (f0.m_bRev) n = -n;
                solid = n.z >= 0 ? offsetSolid(*b, -t, 0, tol, why) : offsetSolid(*b, 0, t, tol, why);
            }
            if (solid && solid->IsValid()) {
                R.shells.push_back(std::shared_ptr<ON_Geometry>(solid.release()));
                any = true;
            }
        }
        if (!any) {
            // A mesh shell: the form's upper faces moved down by the thickness, closed round the edges.
            ON_Mesh m = upper.mesh();
            const int n = m.m_V.Count();
            ON_Mesh out;
            for (int i = 0; i < n; ++i) out.m_V.Append(m.m_V[i]);
            for (int i = 0; i < n; ++i) {
                ON_3dVector nv(m.m_N[i]);
                if (!closedForm && nv.z < 0) nv = -nv;
                out.m_V.Append(ON_3fPoint(ON_3dPoint(m.m_V[i]) - t * nv));
            }
            for (int i = 0; i < m.m_F.Count(); ++i) {
                const ON_MeshFace& f = m.m_F[i];
                out.SetTriangle(out.m_F.Count(), f.vi[0], f.vi[1], f.vi[2]);
                out.SetTriangle(out.m_F.Count(), n + f.vi[0], n + f.vi[2], n + f.vi[1]);
            }
            std::map<long long, int> count;
            for (int i = 0; i < m.m_F.Count(); ++i)
                for (int k = 0; k < 3; ++k) ++count[edgeKey(m.m_F[i].vi[k], m.m_F[i].vi[(k + 1) % 3])];
            for (int i = 0; i < m.m_F.Count(); ++i)
                for (int k = 0; k < 3; ++k) {
                    const int a = m.m_F[i].vi[k], b = m.m_F[i].vi[(k + 1) % 3];
                    if (count[edgeKey(a, b)] != 1) continue;
                    out.SetQuad(out.m_F.Count(), b, a, n + a, n + b);
                }
            out.ComputeFaceNormals();
            out.ComputeVertexNormals();
            if (out.m_F.Count()) {
                R.shells.push_back(std::make_shared<ON_Mesh>(out));
                if (!nurbs.breps.empty())
                    note("The shell could not be thickened as a polysurface here: it is drawn as a mesh.", "这里没法把壳加厚成多重曲面：画成了网格。");
            }
        }
    }

    void rulings(double spacing, const RoleSize& rs)
    {
        if (nurbs.faces.empty()) return;
        std::vector<std::pair<int, UvLine>> all;
        for (int fi = 0; fi < int(nurbs.faces.size()); ++fi)
            for (UvLine& l : isoLines(nurbs.faces[size_t(fi)], spacing)) all.push_back({fi, std::move(l)});
        RoleSize line = rs;
        line.section = "line";
        addUvLines(all, Role::Secondary, line, "ruling (setting-out line)");
    }

    void folds(const RoleSize& rs)
    {
        int n = 0;
        for (const auto& b : nurbs.breps)
            for (int ei = 0; ei < b->m_E.Count(); ++ei) {
                const ON_BrepEdge& e = b->m_E[ei];
                if (e.m_ti.Count() != 2) continue;
                const ON_3dPoint mid = e.PointAt(e.Domain().Mid());
                ON_3dVector n0, n1;
                for (int k = 0; k < 2; ++k) {
                    const ON_BrepTrim& tr = b->m_T[e.m_ti[k]];
                    const ON_BrepFace* f = tr.Face();
                    if (!f) continue;
                    const ON_2dPoint uv = tr.PointAt(tr.Domain().Mid());
                    ON_3dVector nn = f->SurfaceOf()->NormalAt(uv.x, uv.y);
                    if (f->m_bRev) nn = -nn;
                    (k == 0 ? n0 : n1) = nn;
                }
                (void)mid;
                if (n0 * n1 > std::cos(10 * ON_PI / 180)) continue;
                ON_Polyline pl;
                for (int i = 0; i <= 16; ++i) pl.Append(e.PointAt(e.Domain().ParameterAt(i / 16.0)));
                RoleSize line = rs;
                line.section = "line";
                add(member(pl, Role::Secondary, line, "fold line"));
                ++n;
            }
        if (!n)
            note("The form has no folds: FoldedShell folds a surface (ridges and valleys); here the plate is drawn as a shell.",
                 "形体没有折线：FoldedShell 可以把曲面折起来（脊和谷）；这里先把板画成壳。");
    }

    // ---- frames (regular structure + skin, core and trusses, suspended)

    struct Col {
        double x, y, top;
        int i, j;
    };

    // `edge` > 0 (card 77K, the regular frame inside a skin): the outer column lines that far inside the plan's edge (a
    // facade zone), the bays between them as near `spacing` as they divide, so the skin's brackets stay short on a box;
    // 0: columns in the middle of `spacing` cells (half a bay in from the edge).
    std::vector<Col> columnGrid(double spacing, double gap, const std::function<bool(double, double)>& inPlan = {}, double edge = 0)
    {
        const ON_BoundingBox b = planBox();
        const double W = b.m_max.x - b.m_min.x, D = b.m_max.y - b.m_min.y;
        const bool inset = edge > 0 && W > 2 * edge + 1e-9 && D > 2 * edge + 1e-9;
        const double Wi = inset ? W - 2 * edge : W, Di = inset ? D - 2 * edge : D;
        const int nx = inset ? std::max(1, int(std::lround(Wi / spacing))) + 1 : std::max(1, int(std::lround(W / spacing)));
        const int ny = inset ? std::max(1, int(std::lround(Di / spacing))) + 1 : std::max(1, int(std::lround(D / spacing)));
        std::vector<Col> cols;
        const double minH = mToUnits(2.6);
        for (int i = 0; i < nx; ++i)
            for (int j = 0; j < ny; ++j) {
                const double x = inset ? b.m_min.x + edge + Wi * i / (nx - 1) : b.m_min.x + W * (i + 0.5) / nx;
                const double y = inset ? b.m_min.y + edge + Di * j / (ny - 1) : b.m_min.y + D * (j + 0.5) / ny;
                if (inPlan && !inPlan(x, y)) continue;
                const auto h = underside(x, y);
                if (!h) continue;
                const double top = *h - gap;
                if (top - groundZ < minH) continue;
                cols.push_back({x, y, top, i, j});
            }
        gridNx = nx, gridNy = ny;
        return cols;
    }
    int gridNx = 0, gridNy = 0;

    // Columns and the beams between neighbours: at the lower of the two tops, and at each floor below.
    void frame(const std::vector<Col>& cols, const RoleSize& beam, const RoleSize& col, std::vector<ON_Line>* segsOut)
    {
        std::map<std::pair<int, int>, const Col*> at;
        for (const Col& c : cols) at[{c.i, c.j}] = &c;
        std::set<std::pair<long long, long long>> joints;
        auto joint = [&](double x, double y, double z) { R.nodes.push_back(ON_3dPoint(x, y, z)); };
        for (const Col& c : cols) {
            column(ON_3dPoint(c.x, c.y, c.top), col);
            if (segsOut) segsOut->push_back(ON_Line(ON_3dPoint(c.x, c.y, groundZ), ON_3dPoint(c.x, c.y, c.top)));
            joint(c.x, c.y, c.top);
            for (double z : levels(true))
                if (z < c.top - mToUnits(0.5)) joint(c.x, c.y, z);
            for (const auto& [di, dj] : {std::pair<int, int>{1, 0}, {0, 1}}) {
                const auto it = at.find({c.i + di, c.j + dj});
                if (it == at.end()) continue;
                const Col& o = *it->second;
                const double zb = std::min(c.top, o.top);
                std::vector<double> zs{zb};
                for (double z : levels(true))
                    if (z < zb - mToUnits(0.5)) zs.push_back(z);
                for (double z : zs) {
                    ON_Polyline pl;
                    pl.Append(ON_3dPoint(c.x, c.y, z));
                    pl.Append(ON_3dPoint(o.x, o.y, z));
                    Member m = member(pl, Role::Primary, beam, z == zb ? "roof beam" : "floor beam");
                    add(m);
                    if (segsOut) segsOut->push_back(ON_Line(pl[0], pl[1]));
                }
            }
        }
    }
    std::vector<double> levels(bool storeysWhenNone = false) const
    {
        std::vector<double> out;
        for (double z : rq.floors)
            if (z > groundZ + mToUnits(2.0)) out.push_back(z);
        // Card 77K: no floors given: a storey about every 4 m, so the frame has floor beams along its edges and the skin's
        // brackets reach the nearest floor (not a column half a bay away); the roof beams stay at each column's top.
        if (storeysWhenNone && rq.floors.empty() && tree) {
            const double top = tree->box().m_max.z, h = rq.storeyHeight > 0 ? rq.storeyHeight : mToUnits(4.0);
            for (double z = groundZ + h; z < top - mToUnits(2.0); z += h) out.push_back(z);
        }
        return out;
    }

    // Brackets from the skin to the nearest frame member; marks where the skin is farthest from the frame.
    void brackets(const std::vector<ON_Line>& frameSegs, double spacing, const RoleSize& rs)
    {
        if (frameSegs.empty()) return;
        const ON_Mesh base = form.mesh();
        IsoRemeshSettings is;
        is.length = spacing;
        is.rounds = 3;
        const TriangleTree* ref = tree.get();
        is.project = [ref, spacing](const ON_3dPoint& p) {
            const auto n = ref->nearest(p, 4 * spacing);
            return n.triangle >= 0 ? n.point : p;
        };
        ON_Mesh even = isotropicRemesh(base, is);
        if (even.m_F.Count() == 0) even = base;
        FormMesh em;
        addMeshTo(em, even);
        weldForm(em, size * 1e-7);
        std::vector<LayoutResult::Far> all;
        // Card 77K: the frame's top (its roof beams) and plan: a roof skin over the frame lies on a deck spanning between
        // the roof beams, so it is carried straight down to that level, not by a bracket to the nearest beam.
        double topZ = -1e300;
        ON_BoundingBox plan;
        for (const ON_Line& l : frameSegs) {
            topZ = std::max({topZ, l.from.z, l.to.z});
            plan.Set(l.from, true);
            plan.Set(l.to, true);
        }
        // A bracket is drawn as a bar: ending on the skin with its middle, a slanting one's corners came out of the wall. It
        // ends short of the skin by as much as they reach, and one running along a facade (at a corner) lies inside it.
        std::vector<std::vector<ON_3dVector>> facing(em.p.size());  // the planes meeting at each point, looking out
        double volume = 0;
        for (const auto& t : em.t) volume += em.p[size_t(t[0])] * ON_CrossProduct(em.p[size_t(t[1])] - ON_3dPoint::Origin, em.p[size_t(t[2])] - ON_3dPoint::Origin);
        for (const auto& t : em.t) {
            ON_3dVector n = ON_CrossProduct(em.p[size_t(t[1])] - em.p[size_t(t[0])], em.p[size_t(t[2])] - em.p[size_t(t[0])]);
            if (!n.Unitize()) continue;
            if (volume < 0) n = -n;
            for (int k = 0; k < 3; ++k) {
                auto& f = facing[size_t(t[k])];
                if (std::none_of(f.begin(), f.end(), [&](const ON_3dVector& o) { return o * n > 0.99; })) f.push_back(n);
            }
        }
        for (size_t i = 0; i < em.p.size(); ++i) {
            const ON_3dPoint p = em.p[i];
            if (p.z - groundZ < mToUnits(0.6)) continue;
            double best = 1e300;
            ON_3dPoint at;
            for (const ON_Line& l : frameSegs) {
                double t = 0;
                l.ClosestPointTo(p, &t);
                const ON_3dPoint q = l.PointAt(std::clamp(t, 0.0, 1.0));
                const double d = q.DistanceTo(p);
                if (d < best) best = d, at = q;
            }
            if (p.z >= topZ && p.x >= plan.m_min.x && p.x <= plan.m_max.x && p.y >= plan.m_min.y && p.y <= plan.m_max.y &&
                p.z - topZ < best)
                best = p.z - topZ, at = ON_3dPoint(p.x, p.y, topZ);
            if (best > 1e299) continue;
            ON_Polyline pl;
            pl.Append(p);
            pl.Append(at);
            Member m = member(pl, Role::Bracket, rs, "skin bracket");
            ON_3dVector out = p - at;
            if (out.Unitize()) {
                const double h = 0.5 * std::hypot(m.depth, m.width), clear = mToUnits(0.1);  // within the wall, not flush with it
                double back = 0;
                ON_3dVector aside = ON_3dVector::ZeroVector;
                for (const ON_3dVector& n : facing[i]) {
                    const double c = out * n;
                    if (c > 0.2) back = std::max(back, (h * std::sqrt(std::max(0.0, 1 - c * c)) + clear) / c);
                    else aside -= (h + clear) * n;
                }
                m.line[0] = p - std::min(back, 0.5 * best) * out + aside;
                m.line[1] = at + aside;
            }
            add(m);
            all.push_back({p, at, best});
            R.longestBracket = std::max(R.longestBracket, best);
        }
        R.panels += int(em.t.size());
        std::sort(all.begin(), all.end(), [](const LayoutResult::Far& a, const LayoutResult::Far& b) { return a.distance > b.distance; });
        for (const auto& f : all) {
            bool apart = true;
            for (const auto& g : R.farthest) apart = apart && g.skin.DistanceTo(f.skin) > 4 * spacing;
            if (apart) R.farthest.push_back(f);
            if (R.farthest.size() >= 3) break;
        }
        note("Skin panels counted at the bracket spacing (" + fmtLen(spacing) + ", triangles, all flat).", "表皮嵌板按托架间距（" + fmtLen(spacing) + "，三角形，都是平的）计数。");
    }

    std::string fmtLen(double units) const
    {
        char b[48];
        const double m = units * mpu;
        std::snprintf(b, sizeof b, m < 10 ? "%.1f m" : "%.0f m", m);
        return b;
    }

    // The plan region the supports hold (their hull), for the core systems.
    std::vector<ON_2dPoint> supportHull() const
    {
        std::vector<ON_2dPoint> pts;
        for (const SupportGroup& g : R.read.supports) {
            for (const ON_3dPoint& p : g.points) pts.push_back(ON_2dPoint(p.x, p.y));
            for (const ON_Line& l : g.lines) pts.push_back(ON_2dPoint(l.from.x, l.from.y)), pts.push_back(ON_2dPoint(l.to.x, l.to.y));
        }
        if (pts.size() < 3) return pts;
        std::sort(pts.begin(), pts.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
        auto cross = [](const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
        std::vector<ON_2dPoint> h(2 * pts.size());
        size_t k = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
            h[k++] = pts[i];
        }
        for (size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
            while (k >= t && cross(h[k - 2], h[k - 1], pts[i - 1]) <= 0) --k;
            h[k++] = pts[i - 1];
        }
        h.resize(k - 1);
        return h;
    }
    static bool inHull(const std::vector<ON_2dPoint>& h, double x, double y, double margin)
    {
        if (h.size() < 3) return true;
        for (size_t i = 0; i < h.size(); ++i) {
            const ON_2dPoint &a = h[i], &b = h[(i + 1) % h.size()];
            ON_2dVector e = b - a;
            const double L = e.Length();
            if (L <= 0) continue;
            const double c = (e.x * (y - a.y) - e.y * (x - a.x)) / L;
            if (c < margin) return false;
        }
        return true;
    }

    // A box-shaped core (walls `wall` thick) from the ground up to `top`.
    void core(double cx, double cy, double side, double top, double wall)
    {
        ON_Mesh m;
        const double z0 = groundZ;
        auto box = [&](double x0, double y0, double x1, double y1) {
            const int b = m.m_V.Count();
            const double xs[2] = {x0, x1}, ys[2] = {y0, y1}, zs[2] = {z0, top};
            for (int k = 0; k < 8; ++k) m.m_V.Append(ON_3fPoint(ON_3dPoint(xs[(k & 1) ^ ((k >> 1) & 1)], ys[(k >> 1) & 1], zs[k >> 2])));
            const int q[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
            for (const auto& f : q) m.SetQuad(m.m_F.Count(), b + f[0], b + f[1], b + f[2], b + f[3]);
        };
        const double h = side / 2;
        box(cx - h, cy - h, cx + h, cy - h + wall);
        box(cx - h, cy + h - wall, cx + h, cy + h);
        box(cx - h, cy - h + wall, cx - h + wall, cy + h - wall);
        box(cx + h - wall, cy - h + wall, cx + h, cy + h - wall);
        m.ComputeFaceNormals();
        m.ComputeVertexNormals();
        R.shells.push_back(std::make_shared<ON_Mesh>(m));
        coreBox = ON_BoundingBox(ON_3dPoint(cx - h, cy - h, z0), ON_3dPoint(cx + h, cy + h, top));
        R.nodes.push_back(ON_3dPoint(cx, cy, top));
    }
    ON_BoundingBox coreBox;

    // A truss under the form along a plan line, its top chord just under the form.
    void trussUnder(const ON_2dPoint& a, const ON_2dPoint& b, double depth, double gap, const RoleSize& chord, const RoleSize& web, Role role,
                    const std::string& what)
    {
        const double L = a.DistanceTo(b);
        if (!(L > tol)) return;
        const int n = std::max(2, int(std::lround(L / std::max(depth, tol))));
        ON_Polyline top;
        for (int i = 0; i <= n; ++i) {
            const ON_2dPoint q = a + (b - a) * (double(i) / n);
            const auto h = topAt(q.x, q.y);  // the truss in the top storey, its top chord just under the form's top
            if (!h) continue;
            top.Append(ON_3dPoint(q.x, q.y, *h - gap));
        }
        if (top.Count() < 2) return;
        truss(top, depth, chord, web, role, what);
    }

    void cantileverAddOn(bool ownTrusses)
    {
        const Features& f = R.read.f;
        const json::Value* c = data().get("cantilever");
        if (!c || ownTrusses) return;
        const double ratio = c->num("ratio", 0.15), minM = c->num("min_m", 3);
        if (!(f.cantileverRatio > ratio) || !(f.cantilever * mpu > minM) || !f.cantileverAt.IsValid()) return;
        const RoleSize td = roleSize(c, "truss", sys, mat, material, f, mpu), ch = roleSize(c, "chord", sys, mat, material, f, mpu),
                       wb = roleSize(c, "web", sys, mat, material, f, mpu);
        const double depth = mmToUnits(td.depthMm);
        // From the nearest supported point (the hull) to the tip.
        const auto hull = supportHull();
        ON_2dPoint tip(f.cantileverAt.x, f.cantileverAt.y), from = tip;
        double best = 1e300;
        for (size_t i = 0; i < hull.size(); ++i) {
            const ON_2dPoint &a = hull[i], &b = hull[(i + 1) % hull.size()];
            ON_2dVector e = b - a;
            const double L2 = e.x * e.x + e.y * e.y;
            const double t = L2 > 0 ? std::clamp(((tip - a).x * e.x + (tip - a).y * e.y) / L2, 0.0, 1.0) : 0;
            const ON_2dPoint q = a + t * e;
            if (q.DistanceTo(tip) < best) best = q.DistanceTo(tip), from = q;
        }
        if (hull.size() < 3 || from.DistanceTo(tip) < mToUnits(1)) return;
        // Back into the supported part by a third of the cantilever, so the truss is anchored.
        ON_2dVector dir = tip - from;
        dir.Unitize();
        const ON_2dPoint start = from - (0.35 * f.cantilever) * dir;
        trussUnder(start, tip, depth, mToUnits(0.3), ch, wb, Role::Cantilever, "cantilever truss");
        char b[200];
        std::snprintf(b, sizeof b, "The form overhangs %.1f m: a cantilever truss about %.1f m deep carries it.", f.cantilever * mpu, depth * mpu);
        char z[200];
        std::snprintf(z, sizeof z, "形体悬挑 %.1f 米：加一榀约 %.1f 米高的悬挑桁架。", f.cantilever * mpu, depth * mpu);
        note(b, z);
    }

    // ---- supports
    void supports(const RoleSize& rs, const std::string& kind)
    {
        if (!rs.set) return;
        const Features& f = R.read.f;
        const double pier = std::clamp(mmToUnits(rs.depthMm), mToUnits(0.8), mToUnits(1.8));
        auto pierAt = [&](const ON_3dPoint& p) {
            ON_Polyline pl;
            pl.Append(ON_3dPoint(p.x, p.y, groundZ - 0.6 * pier));
            pl.Append(ON_3dPoint(p.x, p.y, groundZ + 0.25 * pier));
            Member m = member(pl, Role::Support, {"pier", 0, true}, "pier");
            m.depth = m.width = pier;
            add(std::move(m));
        };
        const bool beams = kind == "edge_beam" || kind == "edge_beam_piers";
        for (const SupportGroup& g : R.read.supports) {
            if (g.lines.empty()) {
                pierAt(g.centre);
                continue;
            }
            if (beams) {
                // The ground edges chained into runs.
                std::vector<std::pair<long long, long long>> segs;
                std::map<std::array<long long, 2>, long long> ids;
                std::vector<ON_3dPoint> pts;
                auto id = [&](const ON_3dPoint& p) {
                    const std::array<long long, 2> k{std::llround(p.x / (size * 1e-5)), std::llround(p.y / (size * 1e-5))};
                    const auto it = ids.find(k);
                    if (it != ids.end()) return it->second;
                    ids[k] = (long long)pts.size();
                    pts.push_back(p);
                    return (long long)pts.size() - 1;
                };
                for (const ON_Line& l : g.lines) segs.push_back({id(l.from), id(l.to)});
                for (const auto& chain : chainKeys(segs)) {
                    ON_Polyline pl;
                    for (size_t i = 0; i < chain.size(); ++i) {
                        const int s = chain[i] >= 0 ? chain[i] : ~chain[i];
                        const bool fwd = chain[i] >= 0;
                        const long long a = fwd ? segs[size_t(s)].first : segs[size_t(s)].second, b = fwd ? segs[size_t(s)].second : segs[size_t(s)].first;
                        if (i == 0) pl.Append(pts[size_t(a)]);
                        pl.Append(pts[size_t(b)]);
                    }
                    if (pl.Count() < 2) continue;
                    Member m = member(pl, Role::Support, rs, kind == "edge_beam_piers" ? "edge beam on piers" : "ground beam");
                    add(m);
                    if (kind == "edge_beam_piers") {
                        const ON_Polyline at = resample(pl, mToUnits(6));
                        for (int i = 0; i < at.Count(); ++i) pierAt(at[i]);
                    }
                }
            } else if (kind == "piers_at_ends")
                for (const ON_3dPoint& p : g.points)
                    if (&p == &g.points.front() || &p == &g.points.back()) pierAt(p);
        }
        if (kind == "piers_at_ends")
            for (const ON_3dPoint& p : archFeet) pierAt(p);
        if (kind == "masts") {
            // Masts at the high corners of the free edges, tied back to the ground.
            const RoleSize tie{"cable", 30, true};
            for (const ON_Polyline& e : freeEdges)
                for (int i = 0; i < e.Count(); ++i) {
                    const bool end = i == 0 || i == e.Count() - 1;
                    bool corner = end;
                    if (!end) {
                        ON_3dVector a = e[i] - e[i - 1], b = e[i + 1] - e[i];
                        corner = a.Unitize() && b.Unitize() && a * b < std::cos(35 * ON_PI / 180);
                    }
                    if (!corner || e[i].z - groundZ < mToUnits(2.5)) continue;
                    if (end && e.IsClosed() && i == e.Count() - 1) continue;
                    ON_Polyline mast;
                    mast.Append(ON_3dPoint(e[i].x, e[i].y, groundZ));
                    mast.Append(e[i] + mToUnits(1.0) * ON_3dVector::ZAxis);
                    add(member(mast, Role::Support, rs, "mast"));
                    // The tie: outward from the form's middle, at 45 degrees.
                    const ON_BoundingBox b = planBox();
                    ON_3dVector out(e[i].x - b.Center().x, e[i].y - b.Center().y, 0);
                    if (!out.Unitize()) out = ON_3dVector::XAxis;
                    const double h = mast[1].z - groundZ;
                    ON_Polyline tieLine;
                    tieLine.Append(mast[1]);
                    tieLine.Append(ON_3dPoint(e[i].x, e[i].y, groundZ) + h * out);
                    add(member(tieLine, Role::Support, tie, "tie-back"));
                }
        }
        (void)f;
    }

    void edges(const RoleSize& rs)
    {
        if (!rs.set) return;
        const std::string what = rs.section == "cable" ? "edge cable" : "edge beam";
        for (const ON_Polyline& e : freeEdges) {
            Member m = member(e, Role::Edge, rs, what);
            for (int i = 0; i < e.Count(); ++i) m.up.push_back(normalNear(e[i]));
            add(std::move(m));
        }
    }
};

}  // namespace

// ---------------------------------------------------------------- names

const char* gridKey(Grid g)
{
    switch (g) {
    case Grid::Auto: return "auto";
    case Grid::Triangles: return "triangles";
    case Grid::Quads: return "quads";
    case Grid::Curvature: return "curvature";
    case Grid::Geodesic: return "geodesic";
    case Grid::Slices: return "slices";
    case Grid::Arches: return "arches";
    case Grid::Ribs: return "ribs";
    case Grid::Trusses: return "trusses";
    case Grid::SpaceFrame: return "space_frame";
    case Grid::Diagrid: return "diagrid";
    case Grid::Shell: return "shell";
    case Grid::Frame: return "frame";
    case Grid::CoreTruss: return "core_truss";
    case Grid::Suspended: return "suspended";
    }
    return "auto";
}
const char* gridName(Grid g)
{
    switch (g) {
    case Grid::Auto: return "the system's own";
    case Grid::Triangles: return "even triangles";
    case Grid::Quads: return "even quads (isoparametric lines at about equal lengths)";
    case Grid::Curvature: return "principal curvature lines";
    case Grid::Geodesic: return "geodesics";
    case Grid::Slices: return "parallel slices both ways";
    case Grid::Arches: return "arch lines in one direction with purlins";
    case Grid::Ribs: return "ribs along the larger curvature with secondary beams";
    case Grid::Trusses: return "planar trusses with purlins";
    case Grid::SpaceFrame: return "two-layer space frame";
    case Grid::Diagrid: return "diagrid";
    case Grid::Shell: return "shell";
    case Grid::Frame: return "regular frame inside the form, brackets to the skin";
    case Grid::CoreTruss: return "core with cantilever trusses";
    case Grid::Suspended: return "top trusses with hangers";
    }
    return "";
}
const char* gridNameZh(Grid g)
{
    switch (g) {
    case Grid::Auto: return "体系自己的";
    case Grid::Triangles: return "均匀三角网";
    case Grid::Quads: return "均匀四边形（按长度等分的等参线）";
    case Grid::Curvature: return "主曲率线";
    case Grid::Geodesic: return "测地线";
    case Grid::Slices: return "两个方向的平行切片";
    case Grid::Arches: return "一个方向的拱线加檩条";
    case Grid::Ribs: return "沿大曲率方向的肋加次梁";
    case Grid::Trusses: return "平面桁架加檩条";
    case Grid::SpaceFrame: return "双层空间网架";
    case Grid::Diagrid: return "斜交网格";
    case Grid::Shell: return "壳";
    case Grid::Frame: return "形体里的规则框架，托架连到表皮";
    case Grid::CoreTruss: return "核心筒加悬挑桁架";
    case Grid::Suspended: return "顶部桁架加吊杆";
    }
    return "";
}
std::optional<Grid> gridNamed(const std::string& s0)
{
    const std::string s = lower(s0);
    if (s.empty()) return std::nullopt;
    static const std::vector<std::pair<const char*, Grid>> alias = {
        {"principal_curvature", Grid::Curvature}, {"principal", Grid::Curvature}, {"isoparms", Grid::Quads},  {"isoparm", Grid::Quads},
        {"planar_quads", Grid::Quads},            {"equal", Grid::Quads},         {"waffle", Grid::Slices},   {"geodesics", Grid::Geodesic},
        {"triangulation", Grid::Triangles},       {"spaceframe", Grid::SpaceFrame}};
    for (const auto& [a, g] : alias)
        if (s == a) return g;
    for (int i = 0; i <= int(Grid::Suspended); ++i)
        if (gridKey(Grid(i)) == s) return Grid(i);
    if (s.size() >= 2)
        for (int i = 0; i <= int(Grid::Suspended); ++i)
            if (std::string(gridKey(Grid(i))).rfind(s, 0) == 0) return Grid(i);
    return std::nullopt;
}
const std::vector<Grid>& surfaceGrids()
{
    static const std::vector<Grid> g = {Grid::Triangles, Grid::Quads, Grid::Curvature, Grid::Geodesic, Grid::Slices, Grid::Arches, Grid::Ribs, Grid::Diagrid};
    return g;
}

const char* roleKey(Role r)
{
    switch (r) {
    case Role::Primary: return "primary";
    case Role::Secondary: return "secondary";
    case Role::Edge: return "edge";
    case Role::Support: return "support";
    case Role::Cantilever: return "cantilever";
    case Role::Bracket: return "bracket";
    }
    return "primary";
}
int roleLayer(Role r)
{
    switch (r) {
    case Role::Primary:
    case Role::Cantilever: return 0;
    case Role::Secondary:
    case Role::Edge:
    case Role::Bracket: return 1;
    case Role::Support: return 2;
    }
    return 0;
}

const json::Value& layoutData() { return data(); }

const Section* sectionNamed(const std::string& key)
{
    static const std::map<std::string, Section> all = [] {
        std::map<std::string, Section> m;
        if (const json::Value* s = data().get("sections"))
            for (const auto& [k, v] : s->fields) m[k] = Section{k, v.str("shape", "box"), v.str("label", k), v.str("label_zh", k), v.num("width", 1)};
        return m;
    }();
    const auto it = all.find(key);
    return it == all.end() ? nullptr : &it->second;
}

// ---------------------------------------------------------------- layout

LayoutResult layout(const LayoutRequest& rq, const Library& lib)
{
    const auto t0 = std::chrono::steady_clock::now();
    LayoutResult R;
    R.metersPerUnit = rq.metersPerUnit > 0 ? rq.metersPerUnit : 0.001;
    const double mpu = R.metersPerUnit;
    if (rq.read) R.read = *rq.read;
    else {
        Request sr;
        sr.forms = rq.forms;
        sr.groundZ = rq.groundZ;
        sr.supports = rq.supports;
        sr.metersPerUnit = mpu;
        sr.deviation = rq.deviation;
        sr.count = 0;
        R.read = suggest(sr, lib);
    }
    if (!R.read.ok) {
        R.error = R.read.error.empty() ? "StructureLayout: the form could not be read." : R.read.error;
        return R;
    }
    if (R.read.needSupports) {
        R.needSupports = true;
        R.error = "StructureLayout: nothing touches the ground; pick the support points (Supports=Pick).";
        return R;
    }
    // ---- the system
    const System* sys = nullptr;
    if (!rq.system.empty()) {
        sys = lib.find(rq.system);
        if (!sys) {
            R.error = "StructureLayout: no system called \"" + rq.system + "\" (StructureSuggest Show=All lists them).";
            return R;
        }
    } else if (!R.read.shown.empty())
        sys = R.read.ranked[R.read.shown.front()].system;
    if (!sys) {
        R.error = "StructureLayout: no system to lay out.";
        return R;
    }
    R.system = sys;
    Builder B(rq, R, *sys);
    B.mpu = mpu;
    B.recipe = recipeOf(sys->id);
    B.mat = sys->material(rq.material);
    B.material = B.mat ? B.mat->id : "steel";
    R.material = B.material;
    if (!rq.material.empty() && B.mat && B.mat->id != rq.material) {
        R.notes.push_back("This system is not made in " + rq.material + ": " + B.mat->id + " is used.");
        R.notesZh.push_back("这个体系不用 " + rq.material + " 做：用了 " + B.mat->id + "。");
    }
    if (!B.recipe) {
        R.error = "StructureLayout: no layout for the system \"" + sys->id + "\" in data/struct_layout/layouts.json.";
        return R;
    }
    if (!B.prepare()) return R;
    const Features& f = R.read.f;
    const json::Value* rc = B.recipe;
    // ---- the grid
    Grid own = gridNamed(rc->str("grid", "triangles")).value_or(Grid::Triangles);
    Grid g = own;
    if (rq.grid != Grid::Auto) {
        const auto& sg = surfaceGrids();
        if (std::find(sg.begin(), sg.end(), rq.grid) != sg.end()) g = rq.grid;
        else {
            R.notes.push_back(std::string("The grid ") + gridKey(rq.grid) + " is not one a surface takes: the system's own is used.");
            R.notesZh.push_back(std::string("网格 ") + gridKey(rq.grid) + " 不能铺在曲面上：用体系自己的。");
        }
    }
    R.grid = g;
    // ---- spacing
    double spacing = rq.spacing;
    if (!(spacing > 0)) {
        double mm = ruleMm(rc->get("spacing"), *sys, B.mat, f, mpu);
        if (!(mm > 0)) mm = ruleMm(rc->get("fallback_spacing"), *sys, B.mat, f, mpu);
        if (!(mm > 0) && sys->draw.get("spacing_m")) {
            const json::Value* sm = sys->draw.get("spacing_m");
            if (sm->isArray() && sm->items.size() == 2) mm = 500 * (sm->items[0].n + sm->items[1].n);
        }
        if (!(mm > 0)) mm = 2500;
        spacing = B.mmToUnits(mm);
        // Not so fine that a large form gets thousands of lines: at least a share of the size.
        const double minShare = rc->num("spacing_min_share", 0.02);
        if (spacing < minShare * f.size) {
            spacing = minShare * f.size;
            R.notes.push_back("Spacing made larger (" + B.fmtLen(spacing) + ") for the form's size; give Spacing= for the real one.");
            R.notesZh.push_back("间距调大了（" + B.fmtLen(spacing) + "），按形体的大小；要真实的请给 Spacing=。");
        }
    }
    R.spacing = spacing;
    const double secondSpacing = [&] {
        const double mm = ruleMm(rc->get("secondary_spacing"), *sys, B.mat, f, mpu);
        return mm > 0 ? std::max(B.mmToUnits(mm), 0.25 * spacing) : spacing;
    }();
    // A size kept to a share of the grid spacing where the data says so (a grid shell's members of a large span by 52A's
    // span rule would be as deep as the grid is wide).
    std::vector<std::string> cappedRoles;
    auto capped = [&](const char* role) {
        RoleSize rs = B.roleOf(role);
        if (const json::Value* r = rc->get(role); r && r->isObject())
            if (const double share = r->num("max_of_spacing", 0); share > 0 && rs.depthMm > share * spacing * mpu * 1000) {
                R.capped.push_back({role, rs.depthMm, share * spacing * mpu * 1000});
                rs.depthMm = share * spacing * mpu * 1000;
                cappedRoles.push_back(role);
            }
        return rs;
    };
    const RoleSize primary = capped("primary"), secondary = capped("secondary"), edge = capped("edge"), sup = capped("supports");
    if (!cappedRoles.empty()) {
        R.notes.push_back("Member sizes kept to a share of the grid spacing (the span rule gives deeper ones: a larger grid or a second layer carries them).");
        R.notesZh.push_back("杆件尺寸按网格间距的一定比例封顶（按跨度的经验算出来更大：放大网格或者做成双层才放得下）。");
    }
    std::string supportKind = "edge_beam";
    if (const json::Value* s = rc->get("supports")) supportKind = s->str("kind", "edge_beam");
    auto sizeLine = [&](const char* en, const char* zh, const RoleSize& rs) {
        if (!rs.set || rs.depthMm <= 0) return;
        const Section* s = sectionNamed(rs.section);
        char b[160], z[160];
        std::snprintf(b, sizeof b, "%s: %s, about %.0f mm", en, s ? s->label.c_str() : rs.section.c_str(), rs.depthMm);
        std::snprintf(z, sizeof z, "%s：%s，约 %.0f 毫米", zh, s ? s->labelZh.c_str() : rs.section.c_str(), rs.depthMm);
        R.sizes.push_back(b);
        R.sizesZh.push_back(z);
    };
    bool ownTrusses = false;
    const std::string what = sys->draw.str("members").empty() ? "member" : "grid member";
    switch (g) {
    case Grid::Triangles: B.triangles(spacing, primary, "grid member"); break;
    case Grid::Quads: B.quads(spacing, primary, "grid member"); break;
    case Grid::Curvature: B.curvature(spacing, primary, sys->id == "cable_net_membrane" ? "cable" : "grid member"); break;
    case Grid::Geodesic: B.geodesics(spacing, primary, sys->id == "timber_gridshell_bent" ? "lath" : "grid member"); break;
    case Grid::Slices: {
        const json::Value* p = rc->get("primary");
        const json::Value* th = p ? p->get("thickness_mm") : nullptr;
        double t = th ? th->num(B.material, 60) : 60;
        if (primary.section == "plate") B.waffle(spacing, primary, t);
        else B.waffle(spacing, primary, std::max(40.0, primary.depthMm * (sectionNamed(primary.section) ? sectionNamed(primary.section)->width : 0.5)));
        break;
    }
    case Grid::Arches: B.arches(spacing, secondSpacing, primary, secondary.set ? secondary : primary, "arch"); break;
    case Grid::Ribs: B.curvature(spacing, primary, "rib", 1, secondary.set ? &secondary : &primary, secondSpacing, "secondary beam"); break;
    case Grid::Trusses: {
        const RoleSize td = B.roleOf("truss"), ch = B.roleOf("chord"), wb = B.roleOf("web");
        const double depth = B.mmToUnits(td.depthMm > 0 ? td.depthMm : 2000);
        B.trusses(spacing, secondSpacing, depth, ch, wb, secondary, sup);
        sizeLine("Truss depth", "桁架高", td);
        sizeLine("Chords", "弦杆", ch);
        sizeLine("Web", "腹杆", wb);
        ownTrusses = true;
        break;
    }
    case Grid::SpaceFrame: {
        const RoleSize depthRule = [&] {
            RoleSize r;
            r.depthMm = ruleMm(rc->get("primary") ? rc->get("primary")->get("depth") : nullptr, *sys, B.mat, f, mpu);
            return r;
        }();
        const double depth = B.mmToUnits(depthRule.depthMm > 0 ? depthRule.depthMm : 2000);
        B.spaceFrame(spacing, depth, primary, secondary);
        char b[120], z[120];
        std::snprintf(b, sizeof b, "Frame depth: about %.0f mm", depthRule.depthMm);
        std::snprintf(z, sizeof z, "网架高：约 %.0f 毫米", depthRule.depthMm);
        R.sizes.push_back(b);
        R.sizesZh.push_back(z);
        ownTrusses = true;
        break;
    }
    case Grid::Diagrid: {
        double moduleMm = ruleMm(rc->get("module"), *sys, B.mat, f, mpu);
        const double storeyH = rq.storeyHeight > 0 ? rq.storeyHeight : B.mToUnits(3.6);
        double module = moduleMm > 0 ? B.mmToUnits(moduleMm) : 4 * storeyH;
        if (rq.storeys > 0) module = rq.storeys * storeyH;
        else module = std::max(1.0, std::round(module / storeyH)) * storeyH;
        if (rq.spacing > 0) module = rq.spacing;
        R.spacing = module;
        B.diagrid(module, rc->num("angle_deg", 64), storeyH, primary, secondary.set ? secondary : primary);
        char b[120], z[120];
        std::snprintf(b, sizeof b, "Module: %.0f storeys, %.1f m", std::round(module / storeyH), module * mpu);
        std::snprintf(z, sizeof z, "模数：%.0f 层，%.1f 米", std::round(module / storeyH), module * mpu);
        R.sizes.push_back(b);
        R.sizesZh.push_back(z);
        break;
    }
    case Grid::Shell: {
        double tmm = ruleMm(rc->get("shell"), *sys, B.mat, f, mpu);
        if (!(tmm > 0)) tmm = 100;
        B.shell(tmm);
        char b[120], z[120];
        std::snprintf(b, sizeof b, "Shell: about %.0f mm thick (a starting value; edges thickened)", tmm);
        std::snprintf(z, sizeof z, "壳：约 %.0f 毫米厚（起步值，边缘加厚）", tmm);
        R.sizes.push_back(b);
        R.sizesZh.push_back(z);
        const std::string lines = rc->str("lines");
        if (lines == "rulings") B.rulings(spacing, primary);
        if (lines == "folds") B.folds(primary);
        ownTrusses = true;
        break;
    }
    case Grid::Frame: {
        const double gap = B.mToUnits(0.8);
        // Card 77K: the outer columns a facade zone (about 0.8 m) inside the plan's edge, not half a bay: on a box the
        // brackets to the skin are then short (52D's 3 m was often over).
        auto cols = B.columnGrid(spacing, gap, {}, B.mToUnits(0.8));
        if (cols.empty()) {
            B.note("The form is too low inside for a frame (under about 3.4 m): brackets only.", "形体里面太低（不到约 3.4 米），放不下框架：只有托架。");
        }
        // A beam about 1/20 of the bay.
        RoleSize beam = primary;
        if (rc->get("primary") && rc->get("primary")->flag("of_grid")) {
            const SizeRule* r = nullptr;
            if (B.mat)
                for (const SizeRule& s : B.mat->sizes)
                    if (s.of == "span" && (lower(s.member).find("beam") != std::string::npos)) r = &s;
            if (r) beam.depthMm = std::max(r->minMm, 0.5 * (spacing * mpu * 1000 / r->lo + spacing * mpu * 1000 / r->hi));
        }
        std::vector<ON_Line> segs;
        B.frame(cols, beam, sup, &segs);
        B.brackets(segs, secondSpacing, secondary);
        sizeLine("Beams", "梁", beam);
        sizeLine("Columns", "柱", sup);
        sizeLine("Skin brackets", "表皮托架", secondary);
        break;
    }
    case Grid::CoreTruss:
    case Grid::Suspended: {
        const auto hull = B.supportHull();
        double cx = 0, cy = 0, area = 0;
        if (hull.size() >= 3) {
            for (size_t i = 0; i < hull.size(); ++i) {
                const ON_2dPoint &a = hull[i], &b = hull[(i + 1) % hull.size()];
                const double c = a.x * b.y - b.x * a.y;
                area += c, cx += (a.x + b.x) * c, cy += (a.y + b.y) * c;
            }
            cx /= 3 * area, cy /= 3 * area;
            area = std::fabs(area) / 2;
        } else {
            const ON_BoundingBox b = B.planBox();
            cx = b.Center().x, cy = b.Center().y;
            area = (b.m_max.x - b.m_min.x) * (b.m_max.y - b.m_min.y);
        }
        const double side = std::clamp(0.3 * std::sqrt(area), B.mToUnits(6), B.mToUnits(14));
        const auto topC = B.underside(cx, cy);
        const double coreTop = topC ? *topC - B.mToUnits(0.3) : B.planBox().m_max.z;
        const RoleSize coreRule = B.roleOf("core");
        const double wall = B.mmToUnits(coreRule.depthMm > 0 ? coreRule.depthMm : 400);
        B.core(cx, cy, side, coreTop, wall);
        const RoleSize td = B.roleOf("truss"), ch = B.roleOf("chord"), wb = B.roleOf("web");
        const double depth = B.mmToUnits(td.depthMm > 0 ? td.depthMm : 4000);
        sizeLine("Truss depth", "桁架高", td);
        if (g == Grid::CoreTruss) {
            auto cols = B.columnGrid(spacing, B.mToUnits(0.6), [&](double x, double y) {
                return Builder::inHull(hull, x, y, 0.3 * spacing) && !(std::fabs(x - cx) < side / 2 + 0.3 * spacing && std::fabs(y - cy) < side / 2 + 0.3 * spacing);
            });
            B.frame(cols, primary, sup, nullptr);
            if (f.cantileverAt.IsValid() && f.cantilever * mpu > 2) {
                ON_2dPoint tip(f.cantileverAt.x, f.cantileverAt.y);
                ON_2dVector dir(tip.x - cx, tip.y - cy);
                dir.Unitize();
                const ON_2dVector side2(-dir.y, dir.x);
                for (int s : {-1, 1}) {
                    const ON_2dPoint a = ON_2dPoint(cx, cy) + (s * side / 2) * side2;
                    // To the form's edge along that line.
                    ON_2dPoint b = a;
                    for (double d = 0; d < 3 * f.size; d += 0.25 * spacing) {
                        const ON_2dPoint q = a + d * dir;
                        if (!B.underside(q.x, q.y)) break;
                        b = q;
                    }
                    B.trussUnder(a, b, depth, B.mToUnits(0.3), ch, wb, Role::Cantilever, "cantilever truss");
                }
            } else
                B.note("No cantilever to carry: the core and the frame only.", "没有悬挑：只有核心筒和框架。");
            sizeLine("Beams", "梁", primary);
        } else {
            // Top trusses across the whole plan, hangers down to the floors.
            const int ax = B.spanAxis();
            const int planeAxis = ax == 0 ? 1 : 0;
            std::vector<ON_Polyline> tops;
            const ON_BoundingBox pb = B.planBox();
            const double lo = planeAxis == 0 ? pb.m_min.x : pb.m_min.y, hi = planeAxis == 0 ? pb.m_max.x : pb.m_max.y;
            std::vector<double> floors = B.levels();
            if (floors.empty()) {
                const double storeyH = rq.storeyHeight > 0 ? rq.storeyHeight : B.mToUnits(3.6);
                for (double z = B.groundZ + B.mToUnits(4.5); z < coreTop - depth - B.mToUnits(2.5); z += storeyH) floors.push_back(z);
            }
            const RoleSize hanger = B.roleOf("hanger");
            for (double c : Builder::stations(lo, hi, spacing, 0.5 * spacing)) {
                // The top chord just under the form's top, along the span axis.
                ON_Polyline top;
                const double a0 = ax == 0 ? pb.m_min.x : pb.m_min.y, a1 = ax == 0 ? pb.m_max.x : pb.m_max.y;
                const int n = std::max(2, int(std::lround((a1 - a0) / std::max(depth, B.tol))));
                for (int i = 0; i <= n; ++i) {
                    const double a = a0 + (a1 - a0) * i / n;
                    const double x = ax == 0 ? a : c, y = ax == 0 ? c : a;
                    const auto h = B.underside(x, y);
                    if (h) top.Append(ON_3dPoint(x, y, *h - B.mToUnits(0.3)));
                }
                if (top.Count() < 2) continue;
                B.truss(top, depth, ch, wb, Role::Primary, "top truss");
                // Hangers every bay from the bottom chord down to the lowest floor; floor beams along them.
                const ON_Polyline at = Builder::resample(top, spacing);
                ON_Polyline prev;
                for (int i = 0; i < at.Count(); ++i) {
                    const ON_3dPoint b = at[i] - depth * ON_3dVector::ZAxis;
                    if (floors.empty() || b.z <= floors.front()) continue;
                    ON_Polyline hl;
                    hl.Append(b);
                    hl.Append(ON_3dPoint(b.x, b.y, floors.front()));
                    B.add(B.member(hl, Role::Cantilever, hanger, "hanger"));
                    prev.Append(b);
                }
                for (double z : floors) {
                    ON_Polyline beam;
                    for (int i = 0; i < prev.Count(); ++i) beam.Append(ON_3dPoint(prev[i].x, prev[i].y, z));
                    if (beam.Count() >= 2) B.add(B.member(beam, Role::Secondary, primary, "floor beam"));
                }
                tops.push_back(top);
            }
            sizeLine("Hangers", "吊杆", hanger);
            sizeLine("Floor beams", "楼面梁", primary);
            if (tops.empty()) B.note("No room for top trusses inside the form.", "形体里放不下顶部桁架。");
        }
        ownTrusses = true;
        char b[160], z[160];
        std::snprintf(b, sizeof b, "Core: about %.0f x %.0f m, walls %.0f mm", side * mpu, side * mpu, wall * mpu * 1000);
        std::snprintf(z, sizeof z, "核心筒：约 %.0f × %.0f 米，墙厚 %.0f 毫米", side * mpu, side * mpu, wall * mpu * 1000);
        R.sizes.push_back(b);
        R.sizesZh.push_back(z);
        break;
    }
    case Grid::Auto: break;
    }
    (void)what;
    // ---- sizes said
    if (g != Grid::Trusses && g != Grid::Frame && g != Grid::CoreTruss && g != Grid::Suspended && g != Grid::Shell) {
        sizeLine(g == Grid::Arches ? "Arches" : g == Grid::Ribs ? "Ribs" : g == Grid::Slices ? "Ribs (plates)" : "Members", g == Grid::Arches ? "拱" : g == Grid::Ribs ? "肋" : g == Grid::Slices ? "肋板" : "杆件",
                 primary);
        if (g == Grid::Arches || g == Grid::Ribs || g == Grid::SpaceFrame || g == Grid::Diagrid) sizeLine(g == Grid::Diagrid ? "Ring beams" : "Secondary", g == Grid::Diagrid ? "环梁" : "次构件", secondary);
    }
    // ---- edges, supports, cantilever
    if (g != Grid::Frame && g != Grid::CoreTruss && g != Grid::Suspended && g != Grid::Diagrid) B.edges(edge);
    sizeLine("Edges", "边缘", edge);
    B.supports(sup, supportKind);
    if (supportKind != "columns") sizeLine("Supports", "支座", sup);
    B.cantileverAddOn(ownTrusses || sys->id == "cable_net_membrane");
    // ---- totals
    for (const Member& m : R.members) {
        const double L = m.line.Length();
        R.totalLength += L;
        R.roleLength[int(m.role)] += L;
        ++R.roleCount[int(m.role)];
    }
    {
        // Nodes: merged within a hair.
        std::set<std::array<long long, 3>> seen;
        std::vector<ON_3dPoint> uniq;
        const double q = std::max(B.tol * 10, f.size * 1e-5);
        for (const ON_3dPoint& p : R.nodes)
            if (seen.insert({std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)}).second) uniq.push_back(p);
        R.nodes = std::move(uniq);
    }
    if (R.members.empty() && R.shells.empty()) {
        R.error = "StructureLayout: nothing could be laid out on this form with " + sys->id + " (" + gridKey(g) + ").";
        return R;
    }
    R.ok = true;
    R.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return R;
}

}  // namespace dn::structure
