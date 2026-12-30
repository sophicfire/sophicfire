// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72H part 4: a strut lattice inside a solid whose cells follow its surface, graded in depth. See Generative.h.
// Our own code: the skin laid out as quads (QuadRemesh), the solid's signed distance on a grid (VoxelField), each skin
// point marched inwards up the distance's gradient to the layers' depths, struts between them as in Lattice Between.
#include <algorithm>
#include <cmath>
#include <set>

#include "core/QuadRemesh.h"
#include "core/VoxelField.h"
#include "core/nodes/Generative.h"
#include "core/nodes/MeshCraft.h"

namespace dn::nodes::gen {

VolumeLatticeResult volumeLattice(const ON_Mesh& solid, const VolumeLatticeOptions& o)
{
    VolumeLatticeResult r;
    if (!(o.cell > 0)) return r.why = "Cell must be more than 0.", r;
    auto go = [&](double t) { return !o.progress || o.progress(t); };
    TriangleTree tree(trianglesOfMeshes({&solid}));
    if (tree.empty()) return r.why = "The solid has no faces.", r;
    const ON_BoundingBox box = tree.box();
    const double diag = box.Diagonal().Length();
    // The skin.
    double area = 0;
    for (const auto& t : tree.triangles()) area += 0.5 * ON_CrossProduct(t[1] - t[0], t[2] - t[0]).Length();
    const double quads = area / (o.cell * o.cell);
    if (quads > 60000) return r.why = "The cells are too small for the solid (about " + std::to_string(long(quads)) + " on its skin; at most 60000): use a larger Cell.", r;
    if (o.remesh) {
        QuadRemeshSettings s;
        s.targetQuads = std::max(12, int(quads + 0.5));
        s.adaptiveSize = 0;
        s.outputSubD = false;
        s.detectHardEdges = true;
        const QuadRemeshResult q = quadRemesh(solid, s, [&](double t) { return go(0.4 * t); });
        if (!q.ok) return r.why = q.why.empty() ? std::string("The skin could not be laid out in quads.") : q.why, r;
        r.skin.v = q.pts;
        r.skin.f = q.faces;
        r.skin.resetParents();
    } else {
        r.skin = weldPoints(polyFromMesh(solid), 1e-9 * std::max(diag, 1.0));
    }
    if (r.skin.f.empty()) return r.why = "The skin has no faces.", r;
    if (!go(0.45)) return r.why = "Stopped.", r;
    // The signed distance, positive inside: a step of about a third of the thinnest layer.
    const int layers = std::clamp(o.layers, 1, 32);
    const double grade = std::clamp(o.grade, 0.25, 4.0);
    std::vector<double> depth = {0};
    for (int k = 0; k < layers; ++k) depth.push_back(depth.back() + o.cell * std::pow(grade, k));
    SolidFieldSettings fs;
    fs.h = std::max({o.cell * std::min(1.0, std::pow(grade, layers - 1)) / 3, diag / 220, 1e-9});
    ScalarGrid g = solidSignedDistance(tree, fs, [&](double t) { return go(0.45 + 0.35 * t); });
    if (g.count() == 0) return r.why = "Stopped.", r;
    double deepest = 0;
    for (float v : g.v) deepest = std::max(deepest, double(v));
    // March every skin point inwards: up the gradient until the distance is each layer's depth.
    const size_t nv = r.skin.v.size();
    std::vector<std::vector<ON_3dPoint>> at(size_t(layers) + 1, std::vector<ON_3dPoint>(nv));
    std::vector<std::vector<char>> ok(size_t(layers) + 1, std::vector<char>(nv, 0));
    for (size_t i = 0; i < nv; ++i) {
        ON_3dPoint p = r.skin.v[i];
        at[0][i] = p, ok[0][i] = 1;
        bool alive = true;
        for (int k = 1; k <= layers && alive; ++k) {
            const double want = depth[size_t(k)];
            for (int it = 0; it < 80; ++it) {
                const double s = g.sample(p);
                if (s >= want - 0.05 * g.h) break;
                ON_3dVector gr = g.gradient(p);
                const double gl = gr.Length();
                if (gl < 0.3) {  // the middle of the solid (the gradient vanishes): no deeper
                    alive = false;
                    break;
                }
                p += gr / gl * std::min(want - s, 1.5 * g.h);
            }
            if (!alive || g.sample(p) < want - 0.35 * o.cell * std::pow(grade, k - 1)) {
                alive = false;
                break;
            }
            at[size_t(k)][i] = p, ok[size_t(k)][i] = 1;
        }
    }
    if (!go(0.85)) return r.why = "Stopped.", r;
    // Struts.
    std::vector<ON_3dPoint> nodes;
    std::vector<double> nodeDepth;
    std::vector<int> id((size_t(layers) + 1) * nv, -1);
    auto node = [&](int k, size_t i) {
        int& x = id[size_t(k) * nv + i];
        if (x < 0) {
            x = int(nodes.size());
            nodes.push_back(at[size_t(k)][i]);
            nodeDepth.push_back(depth[size_t(k)]);
        }
        return x;
    };
    std::set<std::pair<int, int>> seen;
    std::vector<std::pair<int, int>> struts;
    auto add = [&](int x, int y) {
        if (x == y) return;
        if (seen.insert({std::min(x, y), std::max(x, y)}).second) struts.push_back({x, y});
    };
    // The strut from one point to another, the first one's node made first on every system.
    auto strut = [&](int k0, size_t i0, int k1, size_t i1) {
        const int x = node(k0, i0), y = node(k1, i1);
        add(x, y);
    };
    const PolyEdges E = polyEdges(r.skin);
    const bool cross = o.pattern == LatticeCell::Crossed || o.pattern == LatticeCell::Octet;
    const bool pyramid = o.pattern == LatticeCell::Pyramid || o.pattern == LatticeCell::Octet;
    int made = 0;
    for (int k = 0; k <= layers; ++k) {
        const double cellK = o.cell * std::pow(grade, std::max(0, k - 1));
        bool any = false;
        for (const auto& [i, j] : E.ends) {
            if (!ok[size_t(k)][size_t(i)] || !ok[size_t(k)][size_t(j)]) continue;
            // Columns that came together near the middle: no strut between them.
            if (k > 0 && at[size_t(k)][size_t(i)].DistanceTo(at[size_t(k)][size_t(j)]) < 0.2 * cellK) continue;
            strut(k, size_t(i), k, size_t(j));
            any = true;
        }
        if (any) made = k;
        if (k == layers) break;
        for (size_t i = 0; i < nv; ++i)
            if (ok[size_t(k)][i] && ok[size_t(k) + 1][i] && (o.pattern == LatticeCell::Vertical || cross)) strut(k, i, k + 1, i);
        if (cross)
            for (const auto& [i, j] : E.ends)
                if (ok[size_t(k)][size_t(i)] && ok[size_t(k)][size_t(j)] && ok[size_t(k) + 1][size_t(i)] && ok[size_t(k) + 1][size_t(j)]) {
                    strut(k, size_t(i), k + 1, size_t(j));
                    strut(k, size_t(j), k + 1, size_t(i));
                }
        if (pyramid)
            for (const auto& f : r.skin.f) {
                bool all = true;
                ON_3dPoint c(0, 0, 0);
                for (int i : f) {
                    all = all && ok[size_t(k)][size_t(i)] && ok[size_t(k) + 1][size_t(i)];
                    if (all) c += 0.5 * (at[size_t(k)][size_t(i)] + ON_3dVector(at[size_t(k) + 1][size_t(i)]));
                }
                if (!all) continue;
                nodes.push_back(c / double(f.size()));
                nodeDepth.push_back(0.5 * (depth[size_t(k)] + depth[size_t(k) + 1]));
                const int ci = int(nodes.size()) - 1;
                for (int i : f) add(ci, node(k, size_t(i))), add(ci, node(k + 1, size_t(i)));
            }
    }
    r.layers = made;
    for (size_t k = 1; k <= size_t(layers); ++k)
        for (size_t i = 0; i < nv; ++i)
            if (!ok[k][i] && ok[k - 1][i]) ++r.dropped;
    const double maxDepth = std::max(1e-12, depth[size_t(std::max(1, made))]);
    std::vector<char> used(nodes.size(), 0);
    for (const auto& [x, y] : struts) {
        const ON_Line l(nodes[size_t(x)], nodes[size_t(y)]);
        // A strut that leaves the solid (across a narrow gap or a concave fold) is left out.
        if (g.sample(l.PointAt(0.5)) < -0.15 * o.cell) continue;
        r.struts.push_back(l);
        r.strutDepth.push_back(std::clamp(0.5 * (nodeDepth[size_t(x)] + nodeDepth[size_t(y)]) / maxDepth, 0.0, 1.0));
        used[size_t(x)] = used[size_t(y)] = 1;
    }
    for (size_t i = 0; i < nodes.size(); ++i)
        if (used[i]) {
            r.nodes.push_back(nodes[i]);
            r.nodeDepth.push_back(std::clamp(nodeDepth[i] / maxDepth, 0.0, 1.0));
        }
    (void)deepest;
    return r;
}

ON_Mesh strutTubes(const std::vector<ON_Line>& struts, const std::vector<double>& radius, const std::vector<ON_3dPoint>& nodes,
                   const std::vector<double>& nodeRadius, int sides)
{
    namespace cr = dn::nodes::craft;
    ON_Mesh m;
    for (size_t i = 0; i < struts.size(); ++i) {
        const double rr = i < radius.size() ? radius[i] : (radius.empty() ? 0 : radius.back());
        if (!(rr > 0) || !(struts[i].Length() > 0)) continue;
        ON_Polyline p;
        p.Append(struts[i].from);
        p.Append(struts[i].to);
        cr::sweep(m, p, {}, cr::roundProfile(rr, sides), false);
    }
    for (size_t i = 0; i < nodes.size() && i < nodeRadius.size(); ++i) {
        const double R = nodeRadius[i];
        if (!(R > 0)) continue;
        const ON_3dPoint& c = nodes[i];
        const int base = m.m_V.Count();
        const int segU = 8, segV = 5;
        m.m_V.Append(ON_3fPoint(c + ON_3dVector(0, 0, R)));
        for (int j = 1; j < segV; ++j)
            for (int k = 0; k < segU; ++k) {
                const double th = ON_PI * j / segV, ph = 2 * ON_PI * k / segU;
                m.m_V.Append(ON_3fPoint(c + R * ON_3dVector(std::sin(th) * std::cos(ph), std::sin(th) * std::sin(ph), std::cos(th))));
            }
        m.m_V.Append(ON_3fPoint(c - ON_3dVector(0, 0, R)));
        const int last = m.m_V.Count() - 1;
        for (int k = 0; k < segU; ++k) {
            const int k1 = (k + 1) % segU;
            m.SetTriangle(m.m_F.Count(), base, base + 1 + k1, base + 1 + k);
            for (int j = 0; j + 1 < segV - 1; ++j) {
                const int a = base + 1 + j * segU + k, b = base + 1 + j * segU + k1, c2 = base + 1 + (j + 1) * segU + k1, d = base + 1 + (j + 1) * segU + k;
                m.SetQuad(m.m_F.Count(), a, b, c2, d);
            }
            const int lr = base + 1 + (segV - 2) * segU;
            m.SetTriangle(m.m_F.Count(), last, lr + k, lr + k1);
        }
    }
    if (m.m_F.Count()) {
        m.ComputeFaceNormals();
        m.ComputeVertexNormals();
    }
    return m;
}

}  // namespace dn::nodes::gen
