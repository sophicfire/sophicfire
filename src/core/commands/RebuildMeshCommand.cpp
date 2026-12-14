// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// RebuildMesh (docs/commands/mesh_and_export.md, 修正 2026-11-18, the user: "RebuildMesh ... 不能改目标面数"): like Rebuild
// for curves and surfaces, a mesh is made again with a chosen number of faces. Pick meshes, then set FaceCount (typed
// at the prompt, or the option) and Type, with the result previewed; Enter rebuilds them in place (one undo step).
//   Type=Adjust    (the default; the user, 2026-11-18: "加密变疏为默认") the mesh's own layout made denser or sparser:
//                  more faces: each face cut into n x n (quads into quads, triangles into triangles; every edge into n,
//                  so neighbours match and the shape is exactly the same), n the nearest whole number to the square
//                  root of FaceCount / faces now; fewer faces: ReduceMesh's way (edges collapsed where the shape changes
//                  least), then the triangles paired into quads again where the mesh was mostly quads;
//   Type=Quad      even quads laid out afresh (QuadRemesh's way, every quad about the same size), FaceCount quads;
//   Type=Triangle  the same quads each split along its shorter diagonal, FaceCount triangles;
//   Type=Clean     the faces as they are: only the extra data dropped and the normals worked out again (what RebuildMesh
//                  did before, as Rhino's does).
// Sharp edges stay edges of the result (KeepEdges=Yes): where faces meet at more than 30 degrees, or more than twice the
// mesh's typical bend (so a coarse round mesh's facets are not taken for edges).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/MeshReduce.h"
#include "core/MeshWeld.h"
#include "core/QuadRemesh.h"

namespace dn {
namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

bool is(const std::string& a, const char* b)
{
    if (a.empty() || a.size() > std::strlen(b)) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}

std::string count(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const ON_Mesh* meshIn(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
}

// The quads split into triangles, each along its shorter diagonal.
void splitQuads(ON_Mesh& m)
{
    ON_SimpleArray<ON_MeshFace> faces;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        if (f.IsTriangle()) {
            faces.Append(f);
            continue;
        }
        const double d02 = m.Vertex(f.vi[0]).DistanceTo(m.Vertex(f.vi[2])), d13 = m.Vertex(f.vi[1]).DistanceTo(m.Vertex(f.vi[3]));
        ON_MeshFace a, b;
        if (d02 <= d13) {
            a.vi[0] = f.vi[0], a.vi[1] = f.vi[1], a.vi[2] = a.vi[3] = f.vi[2];
            b.vi[0] = f.vi[0], b.vi[1] = f.vi[2], b.vi[2] = b.vi[3] = f.vi[3];
        } else {
            a.vi[0] = f.vi[0], a.vi[1] = f.vi[1], a.vi[2] = a.vi[3] = f.vi[3];
            b.vi[0] = f.vi[1], b.vi[1] = f.vi[2], b.vi[2] = b.vi[3] = f.vi[3];
        }
        faces.Append(a), faces.Append(b);
    }
    m.m_F = faces;
    m.m_FN.Destroy();
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
}

// Each face cut into n x n: every edge into n pieces (its new points shared by the faces on both sides), a quad into n x n
// quads on its bilinear grid, a triangle into n x n triangles. The points are on the faces, so the shape does not change.
ON_Mesh refineMesh(const ON_Mesh& in, int n)
{
    ON_Mesh out;
    for (int i = 0; i < in.VertexCount(); ++i) out.m_V.Append(ON_3fPoint(in.Vertex(i)));
    std::map<std::pair<int, int>, std::vector<int>> edgePts;  // from the smaller index to the larger: its n - 1 points
    auto edge = [&](int a, int b) {
        const bool flip = a > b;
        const int lo = flip ? b : a, hi = flip ? a : b;
        auto it = edgePts.find({lo, hi});
        if (it == edgePts.end()) {
            std::vector<int> pts;
            for (int k = 1; k < n; ++k) {
                pts.push_back(out.m_V.Count());
                out.m_V.Append(ON_3fPoint((1.0 - double(k) / n) * in.Vertex(lo) + (double(k) / n) * in.Vertex(hi)));
            }
            it = edgePts.emplace(std::make_pair(lo, hi), std::move(pts)).first;
        }
        // The points from a to b, ends included.
        std::vector<int> run = {a};
        if (flip) run.insert(run.end(), it->second.rbegin(), it->second.rend());
        else run.insert(run.end(), it->second.begin(), it->second.end());
        run.push_back(b);
        return run;
    };
    auto add = [&](const ON_3dPoint& p) {
        out.m_V.Append(ON_3fPoint(p));
        return out.m_V.Count() - 1;
    };
    for (int fi = 0; fi < in.FaceCount(); ++fi) {
        const ON_MeshFace& f = in.m_F[fi];
        if (f.IsQuad()) {
            const ON_3dPoint P[4] = {in.Vertex(f.vi[0]), in.Vertex(f.vi[1]), in.Vertex(f.vi[2]), in.Vertex(f.vi[3])};
            const auto e01 = edge(f.vi[0], f.vi[1]), e32 = edge(f.vi[3], f.vi[2]), e03 = edge(f.vi[0], f.vi[3]), e12 = edge(f.vi[1], f.vi[2]);
            // grid[j][i]: i along 0 -> 1, j along 0 -> 3
            std::vector<std::vector<int>> g(size_t(n + 1), std::vector<int>(size_t(n + 1)));
            for (int i = 0; i <= n; ++i) g[0][size_t(i)] = e01[size_t(i)], g[size_t(n)][size_t(i)] = e32[size_t(i)];
            for (int j = 0; j <= n; ++j) g[size_t(j)][0] = e03[size_t(j)], g[size_t(j)][size_t(n)] = e12[size_t(j)];
            for (int j = 1; j < n; ++j)
                for (int i = 1; i < n; ++i) {
                    const double u = double(i) / n, v = double(j) / n;
                    g[size_t(j)][size_t(i)] = add((1 - u) * (1 - v) * P[0] + u * (1 - v) * P[1] + u * v * P[2] + (1 - u) * v * P[3]);
                }
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i)
                    out.SetQuad(out.m_F.Count(), g[size_t(j)][size_t(i)], g[size_t(j)][size_t(i + 1)], g[size_t(j + 1)][size_t(i + 1)], g[size_t(j + 1)][size_t(i)]);
        } else {
            const ON_3dPoint A = in.Vertex(f.vi[0]), B = in.Vertex(f.vi[1]), C = in.Vertex(f.vi[2]);
            const auto eab = edge(f.vi[0], f.vi[1]), eac = edge(f.vi[0], f.vi[2]), ebc = edge(f.vi[1], f.vi[2]);
            // row j (0 at A's side ... n at C): points k = 0 .. n - j, from the A-C side toward the B-C side
            std::vector<std::vector<int>> row(size_t(n + 1));
            for (int j = 0; j <= n; ++j) {
                const int len = n - j;
                row[size_t(j)].resize(size_t(len + 1));
                for (int k = 0; k <= len; ++k) {
                    int v;
                    if (j == 0) v = eab[size_t(k)];
                    else if (k == 0) v = eac[size_t(j)];
                    else if (k == len) v = ebc[size_t(j)];
                    else {
                        const double b = double(k) / n, c = double(j) / n;
                        v = add((1 - b - c) * A + b * B + c * C);
                    }
                    row[size_t(j)][size_t(k)] = v;
                }
            }
            for (int j = 0; j < n; ++j) {
                const auto& r0 = row[size_t(j)];
                const auto& r1 = row[size_t(j + 1)];
                for (int k = 0; k + 1 < int(r0.size()); ++k) {
                    out.SetTriangle(out.m_F.Count(), r0[size_t(k)], r0[size_t(k + 1)], r1[size_t(k)]);
                    if (k + 1 < int(r1.size())) out.SetTriangle(out.m_F.Count(), r0[size_t(k + 1)], r1[size_t(k + 1)], r1[size_t(k)]);
                }
            }
        }
    }
    out.ComputeFaceNormals();
    out.ComputeVertexNormals();
    return out;
}

struct Joins {
    std::vector<int> up;
    explicit Joins(int n) : up(size_t(n)) { for (int i = 0; i < n; ++i) up[size_t(i)] = i; }
    int find(int a)
    {
        while (up[size_t(a)] != a) a = up[size_t(a)] = up[size_t(up[size_t(a)])];
        return a;
    }
    void join(int a, int b) { up[size_t(find(a))] = find(b); }
};

// One step sparser for a mesh mostly of quads, along its own lines (the user, 2026-11-18: "RebuildMesh 变疏，是不是结构线
// 有点太随意了"): every other strip of quads taken out, both ways round, about a quarter of the faces left, the remaining
// edge loops the mesh's own. A strip is the run of quads crossed by one "ring" of edges (each quad's opposite sides); it
// goes by closing up that ring (each of its edges' two ends made one point). Strips are taken greedily, longest first,
// never two side by side. With `sharp` (degrees; 180: none) a strip whose ring would pull a point off a sharp or open
// edge is left, so a box keeps its edges and corners; merged points on such an edge stay on it.
ON_Mesh dropStrips(const ON_Mesh& in, double sharp)
{
    ON_Mesh m(in);
    m.ComputeFaceNormals();
    const ON_MeshTopology& top = m.Topology();
    const int E = top.m_tope.Count(), V = top.m_topv.Count();
    // Sharp and open edges, and how many meet at each point.
    const double cosSharp = std::cos(sharp * ON_PI / 180);
    std::vector<char> sharpEdge(size_t(E), 0);
    std::vector<int> sharpAt(size_t(V), 0);
    for (int e = 0; e < E; ++e) {
        const ON_MeshTopologyEdge& te = top.m_tope[e];
        bool s = te.m_topf_count != 2;
        if (!s && sharp < 180) s = ON_3dVector(m.m_FN[te.m_topfi[0]]) * ON_3dVector(m.m_FN[te.m_topfi[1]]) < cosSharp;
        if (!s) continue;
        sharpEdge[size_t(e)] = 1;
        ++sharpAt[size_t(te.m_topvi[0])], ++sharpAt[size_t(te.m_topvi[1])];
    }
    // Rings: each quad's opposite sides belong together.
    Joins ring(E);
    for (int fi = 0; fi < m.FaceCount(); ++fi)
        if (m.m_F[fi].IsQuad()) {
            const int* e = top.m_topf[fi].m_topei;
            ring.join(e[0], e[2]), ring.join(e[1], e[3]);
        }
    std::map<int, std::vector<int>> rungs;  // ring -> its edges
    for (int e = 0; e < E; ++e) rungs[ring.find(e)].push_back(e);
    // Each ring's strip's neighbours (the rings of the strips beside it), and rings that cannot go.
    std::map<int, std::set<int>> beside;
    std::set<int> keep;
    for (int fi = 0; fi < m.FaceCount(); ++fi) {
        if (!m.m_F[fi].IsQuad()) continue;
        const int* e = top.m_topf[fi].m_topei;
        for (int k = 0; k < 2; ++k) {
            const int r = ring.find(e[k]), rail[2] = {e[k + 1], e[(k + 3) % 4]};
            if (r == ring.find(e[k + 1])) keep.insert(r);  // a ring crossing itself (a twisted strip)
            for (int rl : rail) {
                const ON_MeshTopologyEdge& te = top.m_tope[rl];
                for (int j = 0; j < te.m_topf_count; ++j) {
                    const int g = te.m_topfi[j];
                    if (g == fi || !m.m_F[g].IsQuad()) continue;
                    const int* ge = top.m_topf[g].m_topei;
                    // In g the rail is one side; the strip beside runs across the other pair.
                    for (int q = 0; q < 4; ++q)
                        if (ge[q] == rl) beside[r].insert(ring.find(ge[(q + 1) % 4]));
                }
            }
        }
    }
    // A ring with an edge between two points held on sharp or open edges, the edge itself not sharp (it would fold the
    // part between them flat: a box side's height), or between a held point and a free one across a sharp edge's corner,
    // stays.
    for (const auto& [r, es] : rungs)
        for (int e : es) {
            const ON_MeshTopologyEdge& te = top.m_tope[e];
            const int a = te.m_topvi[0], b = te.m_topvi[1];
            if (sharpEdge[size_t(e)]) continue;
            if (sharpAt[size_t(a)] && sharpAt[size_t(b)]) keep.insert(r);
            if (sharpAt[size_t(a)] >= 3 || sharpAt[size_t(b)] >= 3) keep.insert(r);
        }
    // Longest rings first; one taken blocks the strips beside it.
    std::vector<int> order;
    for (const auto& [r, es] : rungs) order.push_back(r);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return rungs[a].size() > rungs[b].size(); });
    std::set<int> blocked;
    Joins point(V);
    int taken = 0;
    for (int r : order) {
        if (keep.count(r) || blocked.count(r) || rungs[r].size() < 2) continue;
        blocked.insert(r);
        for (int n : beside[r]) blocked.insert(n);
        for (int e : rungs[r]) point.join(top.m_tope[e].m_topvi[0], top.m_tope[e].m_topvi[1]);
        ++taken;
    }
    if (!taken) return in;
    // Each merged point: where its held points are (corners first), else the middle of all of them.
    std::map<int, std::vector<int>> members;
    for (int v = 0; v < V; ++v) members[point.find(v)].push_back(v);
    ON_Mesh out;
    std::map<int, int> index;
    for (const auto& [rep, vs] : members) {
        int most = 0;
        for (int v : vs) most = std::max(most, std::min(sharpAt[size_t(v)], 3));
        ON_3dPoint sum = ON_3dPoint::Origin;
        int n = 0;
        for (int v : vs)
            if (std::min(sharpAt[size_t(v)], 3) == most) sum += ON_3dVector(m.Vertex(top.m_topv[v].m_vi[0])), ++n;
        index[rep] = out.m_V.Count();
        out.m_V.Append(ON_3fPoint(sum / double(n)));
    }
    for (int fi = 0; fi < m.FaceCount(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        const int corners = f.IsQuad() ? 4 : 3;
        std::vector<int> vs;
        for (int k = 0; k < corners; ++k) {
            const int v = index[point.find(top.m_topv_map[f.vi[k]])];
            if (vs.empty() || vs.back() != v) vs.push_back(v);
        }
        while (vs.size() > 1 && vs.back() == vs.front()) vs.pop_back();
        if (vs.size() == 4) out.SetQuad(out.m_F.Count(), vs[0], vs[1], vs[2], vs[3]);
        else if (vs.size() == 3) out.SetTriangle(out.m_F.Count(), vs[0], vs[1], vs[2]);
    }
    out.ComputeFaceNormals();
    out.ComputeVertexNormals();
    if (sharp < 180) unweldMesh(out, sharp, true);  // sharp edges shade sharp
    return out;
}

// Fewer faces, in the mesh's own way. Mostly quads: strips taken out (dropStrips), a step at a time (each about a quarter
// of the faces left), as many steps as bring it nearest `faces`. Otherwise (a triangle mesh has no strips): ReduceMesh's
// collapses (sharp and open edges kept); how close it gets is corrected from what came out (up to three tries).
ON_Mesh coarsenMesh(const ON_Mesh& in, int faces, double sharp)
{
    if (in.QuadCount() * 2 > in.FaceCount()) {
        const int steps = std::max(1, int(std::lround(std::log(double(in.FaceCount()) / std::max(1, faces)) / std::log(4.0))));
        ON_Mesh out(in);
        for (int k = 0; k < steps; ++k) {
            // Triangles have no strips and are left as they are (a pole's fan stays a little denser): pairing them into
            // quads first let strips run through, but bent the lines there (the user, 2026-11-18: "上次那个极点稍密的方案，
            // 感觉还行，现在这个感觉变形了").
            ON_Mesh next = dropStrips(out, sharp);
            if (next.FaceCount() > 0.9 * out.FaceCount() || next.FaceCount() < 1) break;
            out = next;
        }
        return out;
    }
    const bool quads = false;
    ReduceSettings rs;
    rs.creaseAngle = sharp;
    double aim = quads ? 2.0 * faces : faces;
    ON_Mesh best;
    int bestOff = -1;
    for (int round = 0; round < 3; ++round) {
        rs.target = std::max(4, int(std::lround(aim)));
        ON_Mesh out = reduceMesh(in, rs);
        if (quads) quadrangulateMesh(out, 25, 4);
        const int off = std::abs(out.FaceCount() - faces);
        if (bestOff < 0 || off < bestOff) best = out, bestOff = off;
        if (off <= 0.15 * faces || out.FaceCount() == 0) break;
        aim *= double(faces) / out.FaceCount();
    }
    if (!best.HasVertexNormals()) best.ComputeVertexNormals();
    return best;
}

enum class Kind { Adjust, Quad, Triangle, Clean };
const char* kindName(Kind k)
{
    return k == Kind::Adjust ? "Adjust" : k == Kind::Quad ? "Quad" : k == Kind::Triangle ? "Triangle" : "Clean";
}

struct Remembered {
    Kind kind = Kind::Adjust;
    bool keepEdges = true;
};
Remembered& remembered()
{
    static Remembered r;
    return r;
}

// The angle above which an edge counts as sharp: 30 degrees, or twice the angle at which a typical edge of the mesh bends
// (the lower median over its inner edges), whichever is more. A coarse mesh of a round thing (a 10 x 10 MeshSphere:
// every edge about 36 degrees) is faceted, not edged, and keeping its edges would make the rebuilt mesh lumpy along them;
// a box's edges (90 degrees, the rest flat) are kept.
double sharpAngle(const ON_Mesh& m)
{
    ON_Mesh c(m);
    c.ComputeFaceNormals();
    const ON_MeshTopology& top = c.Topology();
    std::vector<double> angles;
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& te = top.m_tope[e];
        if (te.m_topf_count != 2) continue;
        const ON_3dVector a(c.m_FN[te.m_topfi[0]]), b(c.m_FN[te.m_topfi[1]]);
        angles.push_back(std::acos(std::clamp(a * b, -1.0, 1.0)) * 180 / ON_PI);
    }
    if (angles.empty()) return 40;
    std::sort(angles.begin(), angles.end());
    return std::max(40.0, 2 * angles[(angles.size() - 1) / 2]);
}

class RebuildMeshCommand : public Command {
public:
    const char* name() const override { return "RebuildMesh"; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : ctx.doc.selected())
            if (meshIn(ctx.doc, id)) ids.push_back(id);
        if (!ids.empty()) return take(ctx, ids);
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_ids.empty()) {
            if (in.kind == Input::Kind::Enter) {
                std::vector<ObjectId> ids;
                for (ObjectId id : ctx.doc.selected())
                    if (meshIn(ctx.doc, id)) ids.push_back(id);
                if (ids.empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
                return take(ctx, ids);
            }
            return cont(prompt(), "Select meshes in a viewport, then press Enter.");
        }
        if (in.kind == Input::Kind::Enter) return finish(ctx);
        if (in.kind != Input::Kind::Text) return cont(prompt());
        std::string name = in.text, value;
        if (auto eq = name.find('='); eq != std::string::npos) value = name.substr(eq + 1), name = name.substr(0, eq);
        // A number typed at the prompt: the face count.
        char* end = nullptr;
        const double typed = std::strtod(in.text.c_str(), &end);
        if (end && *end == '\0' && end != in.text.c_str()) return setCount(ctx, typed);
        if (is(name, "FaceCount") && name.size() >= 2) {
            if (value.empty()) return cont(prompt(), "Type the number of faces, e.g. FaceCount=2000.");
            return setCount(ctx, std::strtod(value.c_str(), nullptr));
        }
        if (is(name, "Type") && name.size() >= 2) {
            Kind& k = remembered().kind;
            if (value.empty()) k = Kind((int(k) + 1) % 4);
            else if (is(value, "Adjust")) k = Kind::Adjust;
            else if (is(value, "Quad")) k = Kind::Quad;
            else if (is(value, "Triangle")) k = Kind::Triangle;
            else if (is(value, "Clean")) k = Kind::Clean;
            else return cont(prompt(), "Type is Adjust, Quad, Triangle or Clean.");
            return recompute(ctx);
        }
        if (is(name, "KeepEdges") && name.size() >= 5) {
            bool& b = remembered().keepEdges;
            if (value.empty()) b = !b;
            else b = is(value, "Yes");
            return recompute(ctx);
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        // The would-be meshes' edges (the inputs drawn quietly under them).
        pv.quiet.assign(m_ids.begin(), m_ids.end());
        for (const auto& [id, m] : m_results) {
            if (!m || m->FaceCount() > 40000) continue;
            std::map<std::pair<int, int>, bool> seen;
            for (int i = 0; i < m->FaceCount(); ++i) {
                const ON_MeshFace& f = m->m_F[i];
                const int n = f.IsTriangle() ? 3 : 4;
                for (int k = 0; k < n; ++k) {
                    int a = f.vi[k], b = f.vi[(k + 1) % n];
                    if (a > b) std::swap(a, b);
                    if (!seen.emplace(std::make_pair(a, b), true).second) continue;
                    pv.shapes.push_back({m->Vertex(a), m->Vertex(b)});
                }
            }
        }
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_ids.empty()) {
            p.text = "Select meshes to rebuild. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectMeshes;
            return p;
        }
        const Kind k = remembered().kind;
        p.text = k == Kind::Clean ? "Press Enter to rebuild (the faces as they are; extra data dropped, normals worked out again)"
                                 : "Number of faces <" + std::to_string(m_count) + ">. Press Enter to rebuild";
        if (!m_line.empty()) p.text = m_line + " " + p.text;
        if (k != Kind::Clean) p.options.push_back({"FaceCount", std::to_string(m_count)});
        p.options.push_back({"Type", kindName(k)});
        if (k != Kind::Clean) p.options.push_back({"KeepEdges", remembered().keepEdges ? "Yes" : "No"});
        return p;
    }

    Step take(CommandContext& ctx, const std::vector<ObjectId>& ids)
    {
        m_ids = ids;
        // The first mesh's own face count to start from (as Rebuild starts from a curve's point count).
        const ON_Mesh* m = meshIn(ctx.doc, ids.front());
        m_count = m ? std::max(4, m->FaceCount()) : 1000;
        return recompute(ctx);
    }

    Step setCount(CommandContext& ctx, double n)
    {
        if (!std::isfinite(n) || n < 4 || n > 2000000) return cont(prompt(), "Type a number of faces from 4 to 2000000.");
        m_count = int(std::lround(n));
        return recompute(ctx);
    }

    // Every chosen mesh made again with the current settings (shown, and added on Enter).
    Step recompute(CommandContext& ctx)
    {
        m_results.clear();
        m_dropped.clear();
        long faces = 0, before = 0;
        std::string why;
        const Kind k = remembered().kind;
        for (ObjectId id : m_ids) {
            const ON_Mesh* in = meshIn(ctx.doc, id);
            if (!in) continue;
            before += in->FaceCount();
            auto out = std::make_unique<ON_Mesh>(*in);
            if (k == Kind::Clean) {
                if (const std::string w = rebuildMesh(*out); !w.empty()) m_dropped = w;
            } else if (k == Kind::Adjust) {
                const int now = std::max(1, in->FaceCount());
                if (m_count > now) {
                    const int n = std::max(2, int(std::lround(std::sqrt(double(m_count) / now))));
                    *out = refineMesh(*in, n);
                } else if (m_count < now) {
                    *out = coarsenMesh(*in, m_count, remembered().keepEdges ? sharpAngle(*in) : 180.0);
                } else {
                    rebuildMesh(*out);  // the same count: the mesh as it is, tidied
                }
            } else {
                QuadRemeshSettings s;
                s.targetQuads = k == Kind::Triangle ? std::max(2, m_count / 2) : m_count;
                s.adaptiveSize = 0;  // every face about the same size, as a rebuilt curve's points are evenly spread
                s.detectHardEdges = remembered().keepEdges;
                s.hardAngle = sharpAngle(*in);
                s.outputSubD = false;
                std::function<bool(double)> progress;
                if (ctx.progress) {
                    auto f = ctx.progress;
                    progress = [f](double x) { return f("Rebuilding the mesh", x); };
                }
                const QuadRemeshResult r = quadRemesh(*in, s, progress);
                if (ctx.progress) ctx.progress("", 1);
                if (!r.ok) {
                    why = r.why.empty() ? "The mesh could not be rebuilt." : r.why;
                    continue;
                }
                *out = quadRemeshMesh(r);
                if (k == Kind::Triangle) splitQuads(*out);
                if (!out->HasVertexNormals()) out->ComputeVertexNormals();
            }
            // Fewer faces than the sharp edges allow: their points stay, so the count stops short.
            if (k == Kind::Adjust && m_count < in->FaceCount() && out->FaceCount() > 1.15 * m_count && why.empty())
                why = "Sparser goes a step at a time along the mesh's own lines (about a quarter of the faces each), keeping sharp "
                      "edges: this is the nearest it gets.";
            faces += out->FaceCount();
            m_results.emplace_back(id, std::move(out));
        }
        m_note = why;
        m_line = m_results.empty() ? why
                                   : "Preview: " + count(faces, "face", "faces") + " (the mesh has " + std::to_string(before) + ")." +
                                         (why.empty() ? "" : " " + why);
        return cont(prompt());
    }

    Step finish(CommandContext& ctx)
    {
        if (m_results.empty()) return {Step::State::Cancelled, {}, m_line.empty() ? "Nothing was rebuilt." : m_line};
        long before = 0, after = 0;
        std::vector<ObjectId> done;
        for (auto& [id, m] : m_results) {
            if (const ON_Mesh* in = meshIn(ctx.doc, id)) before += in->FaceCount();
            after += m->FaceCount();
            if (ctx.doc.replace(id, *m)) done.push_back(id);
        }
        ctx.doc.setSelection(done);
        return {Step::State::Done, {},
                "Rebuilt " + count(long(done.size()), "mesh", "meshes") + ": " + count(before, "face", "faces") + " -> " +
                    count(after, "face", "faces") + " (" + kindName(remembered().kind) + (m_dropped.empty() ? "" : "; " + m_dropped + " dropped") +
                    "); normals worked out again." + (m_note.empty() ? "" : " " + m_note)};
    }

    std::vector<ObjectId> m_ids;
    int m_count = 1000;
    std::vector<std::pair<ObjectId, std::unique_ptr<ON_Mesh>>> m_results;
    std::string m_line;
    std::string m_note;     // why the count could not be reached (said again when it is done)
    std::string m_dropped;  // Type=Clean: the extra data dropped ("colours and 1 unused vertex")
};

}  // namespace
}  // namespace dn

DN_COMMAND("RebuildMesh", dn::RebuildMeshCommand())
