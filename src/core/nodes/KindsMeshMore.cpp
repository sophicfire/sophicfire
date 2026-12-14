// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// More Mesh nodes (batch 24 card M, docs/commands/mesh_display_nodes.md): faces as corner indices, analysis (closest
// point, evaluating at a mesh parameter, inside or not, face circles and boundaries, edge kinds), primitives (plane,
// spheres), vertex colours (set, spray, blur), editing (cull and delete faces and points, disjoint pieces, unify
// normals, align points, split by a plane), meshing surfaces and polysurfaces, rays (exposure, occlusion, shadow
// outlines) and remeshing (even triangles, quads). Category "Mesh", after batch 23 card A's (KindsMesh.cpp). Added with
// addKindSource.
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <set>

#include "core/IsoRemesh.h"
#include "core/Meshing.h"
#include "core/PolyMesh.h"
#include "core/FeatureLines.h"
#include "core/QuadRemesh.h"
#include "core/Tr.h"
#include "core/VoxelField.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

constexpr int kMaxCount = 1000;

NodeKind meshKind(const char* key, const char* name) { return kind(key, name, "Mesh"); }
Port meshIn() { return in(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry); }

const ON_Mesh* meshArg(const Data& d, std::string& error)
{
    const ON_Mesh* m = ON_Mesh::Cast(geometryOf(d));
    if (!m) error = tr("Needs a mesh.");
    else if (m->m_F.Count() == 0) {
        error = tr("The mesh has no faces.");
        return nullptr;
    }
    return m;
}

bool polyArg(const Data& d, PolyMesh& pm, std::string& error)
{
    const ON_Mesh* m = meshArg(d, error);
    if (!m) return false;
    pm = polyFromMesh(*m);
    return true;
}

Value meshValue(const PolyMesh& pm) { return geometry(new ON_Mesh(meshFromPoly(pm))); }
Value meshValue(ON_Mesh m) { return geometry(new ON_Mesh(std::move(m))); }

Value polylineValue(const std::vector<ON_3dPoint>& pts, bool close)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    if (close && !pts.empty()) pl.Append(pts.front());
    return geometry(new ON_PolylineCurve(pl));
}

bool countIn(const Data& d, long long lo, long long hi, long long& v, std::string& error)
{
    v = integerOf(d);
    if (v < lo || v > hi) {
        error = tr("Counts must be %1 to %2.", (int)lo, (int)hi);
        return false;
    }
    return true;
}

bool positiveIn(const Data& d, double& v, std::string& error)
{
    v = number(d);
    if (!finite(v, error)) return false;
    if (!(v > 0)) {
        error = tr("Sizes must be more than zero.");
        return false;
    }
    return true;
}

// ---- a mesh's triangles in a tree, with where each came from (face, and which half of a quad), kept for the last
// mesh asked about (a long list of points tested against one mesh builds it once).
struct MeshTree {
    TriangleTree tree;
    std::vector<int> face, half;
};

std::shared_ptr<const MeshTree> treeOf(const Value::Geometry& keep, const ON_Mesh& m)
{
    thread_local Value::Geometry lastGeometry;
    thread_local std::shared_ptr<const MeshTree> last;
    if (last && lastGeometry.get() == keep.get()) return last;
    auto t = std::make_shared<MeshTree>();
    std::vector<Triangle3> tris;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        tris.push_back({m.Vertex(mf.vi[0]), m.Vertex(mf.vi[1]), m.Vertex(mf.vi[2])});
        t->face.push_back(f), t->half.push_back(0);
        if (mf.IsQuad()) {
            tris.push_back({m.Vertex(mf.vi[0]), m.Vertex(mf.vi[2]), m.Vertex(mf.vi[3])});
            t->face.push_back(f), t->half.push_back(1);
        }
    }
    t->tree = TriangleTree(std::move(tris));
    lastGeometry = keep, last = t;
    return t;
}

// Triangles of several meshes in one tree (obstructions).
TriangleTree treeOfMeshes(const std::vector<const ON_Mesh*>& meshes) { return TriangleTree(trianglesOfMeshes(meshes)); }

// The weights of p in triangle abc (it lies in it, or near).
std::array<double, 3> barycentric(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector v0 = b - a, v1 = c - a, v2 = p - a;
    const double d00 = v0 * v0, d01 = v0 * v1, d11 = v1 * v1, d20 = v2 * v0, d21 = v2 * v1;
    const double den = d00 * d11 - d01 * d01;
    if (std::abs(den) < 1e-300) return {1, 0, 0};
    const double v = (d11 * d20 - d01 * d21) / den, w = (d00 * d21 - d01 * d20) / den;
    return {1 - v - w, v, w};
}

std::string parameterText(int face, const std::array<double, 4>& w)
{
    char buf[160];
    std::snprintf(buf, sizeof buf, "%d:%.9g,%.9g,%.9g,%.9g", face, w[0], w[1], w[2], w[3]);
    return buf;
}

bool readParameter(const std::string& text, int& face, std::array<double, 4>& w)
{
    const size_t colon = text.find(':');
    if (colon == std::string::npos) return false;
    const auto f = readNumber(text.substr(0, colon));
    if (!f) return false;
    face = int(*f);
    std::string rest = text.substr(colon + 1) + ",";
    std::vector<double> parts;
    std::string cur;
    for (char c : rest) {
        if (c == ',') {
            const auto d = readNumber(cur);
            if (!d) return false;
            parts.push_back(*d);
            cur.clear();
        } else cur += c;
    }
    if (parts.size() != 3 && parts.size() != 4) return false;
    w = {parts[0], parts[1], parts[2], parts.size() == 4 ? parts[3] : 0};
    return true;
}

// A copy of the mesh with only these faces (and, with `shrink`, only the points they use); colours and normals kept.
ON_Mesh subMesh(const ON_Mesh& m, const std::vector<bool>& keepFace, bool shrink)
{
    ON_Mesh out;
    std::vector<int> map(size_t(m.m_V.Count()), -1);
    const bool colours = m.m_C.Count() == m.m_V.Count(), normals = m.m_N.Count() == m.m_V.Count();
    auto use = [&](int v) {
        if (map[size_t(v)] >= 0) return map[size_t(v)];
        map[size_t(v)] = out.m_V.Count();
        out.m_V.Append(m.m_V[v]);
        if (colours) out.m_C.Append(m.m_C[v]);
        if (normals) out.m_N.Append(m.m_N[v]);
        return map[size_t(v)];
    };
    if (!shrink)
        for (int v = 0; v < m.m_V.Count(); ++v) use(v);
    for (int f = 0; f < m.m_F.Count(); ++f) {
        if (!keepFace[size_t(f)]) continue;
        ON_MeshFace nf = m.m_F[f];
        for (int k = 0; k < 4; ++k) nf.vi[k] = use(nf.vi[k]);
        out.m_F.Append(nf);
    }
    if (!normals) setAngleWeightedNormals(out);  // card 39S
    out.ComputeFaceNormals();
    return out;
}

// Neighbours of each point through the faces' sides.
std::vector<std::set<int>> neighbours(const ON_Mesh& m)
{
    std::vector<std::set<int>> n(size_t(m.m_V.Count()));
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        const int c = mf.IsQuad() ? 4 : 3;
        for (int k = 0; k < c; ++k) {
            const int a = mf.vi[k], b = mf.vi[(k + 1) % c];
            if (a == b) continue;
            n[size_t(a)].insert(b);
            n[size_t(b)].insert(a);
        }
    }
    return n;
}

ON_Color colourAt(const Data& list, size_t i)
{
    const Value& v = list[i % list.size()];
    if (const ON_Color* c = v.asColour()) return *c;
    if (auto c = convert(v, Type::Colour); c && c->asColour()) return *c->asColour();
    return ON_Color(0, 0, 0);
}

ON_Color blend(const std::vector<std::pair<double, ON_Color>>& wc)
{
    double r = 0, g = 0, b = 0, a = 0, s = 0;
    for (const auto& [w, c] : wc) {
        r += w * c.Red(), g += w * c.Green(), b += w * c.Blue(), a += w * c.Alpha(), s += w;
    }
    if (!(s > 0)) return ON_Color(0, 0, 0);
    ON_Color c(int(std::lround(r / s)), int(std::lround(g / s)), int(std::lround(b / s)));
    c.SetAlpha(int(std::lround(a / s)));
    return c;
}

std::vector<const ON_Mesh*> meshesIn(const Data& d)
{
    std::vector<const ON_Mesh*> out;
    for (const Value& v : d)
        if (const auto* m = ON_Mesh::Cast(geometryOf(v))) out.push_back(m);
    return out;
}

std::vector<ON_3dVector> unitVectors(const Data& d)
{
    std::vector<ON_3dVector> out;
    for (const Value& v : d) {
        auto c = convert(v, Type::Vector);
        if (!c || !c->asVector()) continue;
        ON_3dVector r = *c->asVector();
        if (r.Unitize()) out.push_back(r);
    }
    return out;
}

// The faces turned to agree with their neighbours (and, for a closed piece, outwards); how many were turned.
int unifyFaces(PolyMesh& pm)
{
    const PolyEdges e = polyEdges(pm);
    std::vector<int> state(pm.f.size(), -1);  // -1 unvisited, 0 kept, 1 flipped
    int flipped = 0;
    auto dirOf = [&](int f, int a, int b) {  // +1 when face f runs a -> b
        const auto& fc = pm.f[size_t(f)];
        for (size_t k = 0; k < fc.size(); ++k) {
            if (fc[k] == a && fc[(k + 1) % fc.size()] == b) return 1;
            if (fc[k] == b && fc[(k + 1) % fc.size()] == a) return -1;
        }
        return 0;
    };
    for (size_t start = 0; start < pm.f.size(); ++start) {
        if (state[start] >= 0) continue;
        std::vector<int> piece{int(start)}, stack{int(start)};
        state[start] = 0;
        while (!stack.empty()) {
            const int f = stack.back();
            stack.pop_back();
            for (int ed : e.faceEdge[size_t(f)]) {
                if (e.faces[size_t(ed)].size() != 2) continue;
                const int g = e.faces[size_t(ed)][0] == f ? e.faces[size_t(ed)][1] : e.faces[size_t(ed)][0];
                if (state[size_t(g)] >= 0) continue;
                const auto [a, b] = e.ends[size_t(ed)];
                const int df = dirOf(f, a, b) * (state[size_t(f)] ? -1 : 1);
                const int dg = dirOf(g, a, b);
                state[size_t(g)] = df == dg ? 1 : 0;  // neighbours must run a shared side opposite ways
                piece.push_back(g);
                stack.push_back(g);
            }
        }
        // A closed piece faces outwards (positive volume).
        bool closed = true;
        for (int f : piece)
            for (int ed : e.faceEdge[size_t(f)]) closed = closed && e.faces[size_t(ed)].size() == 2;
        if (closed) {
            double vol = 0;
            for (int f : piece) {
                std::vector<int> fc = pm.f[size_t(f)];
                if (state[size_t(f)]) std::reverse(fc.begin(), fc.end());
                for (size_t k = 1; k + 1 < fc.size(); ++k)
                    vol += ON_DotProduct(ON_3dVector(pm.v[size_t(fc[0])]),
                                         ON_CrossProduct(ON_3dVector(pm.v[size_t(fc[k])]), ON_3dVector(pm.v[size_t(fc[k + 1])])));
            }
            if (vol < 0)
                for (int f : piece) state[size_t(f)] = 1 - state[size_t(f)];
        }
    }
    for (size_t f = 0; f < pm.f.size(); ++f)
        if (state[f] == 1) {
            std::reverse(pm.f[f].begin(), pm.f[f].end());
            ++flipped;
        }
    return flipped;
}

// The parts of the faces on each side of the plane (a face crossing it is cut; the cut's points are shared).
void splitByPlane(const PolyMesh& pm, const ON_Plane& plane, PolyMesh& above, PolyMesh& below)
{
    const ON_PlaneEquation eq = plane.plane_equation;
    std::vector<double> d(pm.v.size());
    double size = 0;
    for (size_t i = 0; i < pm.v.size(); ++i) {
        d[i] = eq.ValueAt(pm.v[i]);
        size = std::max(size, std::abs(d[i]));
    }
    const double eps = std::max(size, 1.0) * 1e-10;
    above.v = below.v = pm.v;
    std::map<std::pair<int, int>, int> cutAt;
    auto cut = [&](int a, int b) {
        const auto key = std::minmax(a, b);
        const auto it = cutAt.find(key);
        if (it != cutAt.end()) return it->second;
        const double t = d[size_t(a)] / (d[size_t(a)] - d[size_t(b)]);
        const ON_3dPoint p = pm.v[size_t(a)] + t * (pm.v[size_t(b)] - pm.v[size_t(a)]);
        const int id = int(above.v.size());
        above.v.push_back(p);
        below.v.push_back(p);
        cutAt[key] = id;
        return id;
    };
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const auto& fc = pm.f[f];
        bool anyAbove = false, anyBelow = false;
        for (int v : fc) {
            anyAbove = anyAbove || d[size_t(v)] > eps;
            anyBelow = anyBelow || d[size_t(v)] < -eps;
        }
        if (!anyBelow) {
            above.f.push_back(fc);
            above.parent.push_back(int(f));
            continue;
        }
        if (!anyAbove) {
            below.f.push_back(fc);
            below.parent.push_back(int(f));
            continue;
        }
        std::vector<int> up, down;
        for (size_t k = 0; k < fc.size(); ++k) {
            const int a = fc[k], b = fc[(k + 1) % fc.size()];
            const double da = d[size_t(a)], db = d[size_t(b)];
            if (da >= -eps) up.push_back(a);
            if (da <= eps) down.push_back(a);
            if ((da > eps && db < -eps) || (da < -eps && db > eps)) {
                const int x = cut(a, b);
                up.push_back(x);
                down.push_back(x);
            }
        }
        if (up.size() >= 3) {
            above.f.push_back(up);
            above.parent.push_back(int(f));
        }
        if (down.size() >= 3) {
            below.f.push_back(down);
            below.parent.push_back(int(f));
        }
    }
    above.compact();
    below.compact();
}

// Line segments joined end to end into polylines (by point index).
std::vector<std::vector<int>> chains(const std::vector<std::pair<int, int>>& segs)
{
    std::map<int, std::vector<int>> at;
    for (size_t s = 0; s < segs.size(); ++s) {
        at[segs[s].first].push_back(int(s));
        at[segs[s].second].push_back(int(s));
    }
    std::vector<bool> used(segs.size(), false);
    std::vector<std::vector<int>> out;
    // Start at ends that are not joined to two (open chains) first, then loops.
    for (int pass = 0; pass < 2; ++pass)
        for (size_t s0 = 0; s0 < segs.size(); ++s0) {
            if (used[s0]) continue;
            if (pass == 0 && at[segs[s0].first].size() == 2 && at[segs[s0].second].size() == 2) continue;
            int startPoint = at[segs[s0].first].size() != 2 ? segs[s0].first : segs[s0].second;
            if (pass == 1) startPoint = segs[s0].first;
            std::vector<int> chain{startPoint};
            int cur = startPoint;
            int s = int(s0);
            while (s >= 0) {
                used[size_t(s)] = true;
                cur = segs[size_t(s)].first == cur ? segs[size_t(s)].second : segs[size_t(s)].first;
                chain.push_back(cur);
                s = -1;
                for (int o : at[cur])
                    if (!used[size_t(o)]) {
                        s = o;
                        break;
                    }
            }
            out.push_back(std::move(chain));
        }
    return out;
}

std::vector<NodeKind> meshMoreKinds()
{
    std::vector<NodeKind> ks;

    // ---- faces as corner indices (Construct Mesh's face text)
    {
        NodeKind k = meshKind("mesh.deconstruct_face", QT_TRANSLATE_NOOP("DNURBS", "Deconstruct Face"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Face"), Type::Text, text("0,1,2,3"))};
        k.outputs = {out("A", Type::Integer), out("B", Type::Integer), out("C", Type::Integer), out("D", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<int> f;
            if (!readFace(words(a.in[0]), f) || f.size() < 3 || f.size() > 4) {
                error = tr("A face is three or four point indices, like 0,1,2,3.");
                return false;
            }
            for (int i = 0; i < 4; ++i) a.out[size_t(i)].push_back(Value::integer(f[size_t(std::min(i, int(f.size()) - 1))]));
            return true;
        };
        ks.push_back(std::move(k));
    }
    for (bool quad : {true, false}) {
        NodeKind k = meshKind(quad ? "mesh.quad_face" : "mesh.triangle_face", quad ? QT_TRANSLATE_NOOP("DNURBS", "Mesh Quad") : QT_TRANSLATE_NOOP("DNURBS", "Mesh Triangle"));
        k.inputs = {in("A", Type::Integer, integer(0)), in("B", Type::Integer, integer(1)), in("C", Type::Integer, integer(2))};
        if (quad) k.inputs.push_back(in("D", Type::Integer, integer(3)));
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Face"), Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<int> f;
            for (const Data& d : a.in) {
                const long long i = integerOf(d);
                if (i < 0) {
                    error = tr("Point indices start at 0.");
                    return false;
                }
                f.push_back(int(i));
            }
            a.out[0].push_back(Value::text(faceText(f)));
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- analysis
    {
        NodeKind k = meshKind("mesh.face_boundaries", QT_TRANSLATE_NOOP("DNURBS", "Face Boundaries"));
        k.inputs = {meshIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Boundaries"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!polyArg(a.in[0], pm, error)) return false;
            for (const auto& f : pm.f) {
                std::vector<ON_3dPoint> pts;
                for (int v : f) pts.push_back(pm.v[size_t(v)]);
                a.out[0].push_back(polylineValue(pts, true));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.face_circles", QT_TRANSLATE_NOOP("DNURBS", "Face Circles"));
        k.inputs = {meshIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Circles"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Centres"), Type::Point), out(QT_TRANSLATE_NOOP("DNURBS", "Ratio"), Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!polyArg(a.in[0], pm, error)) return false;
            int flat = 0;
            for (const auto& f : pm.f) {
                // The circle through the first three corners; ratio: twice the inscribed radius over the circumscribed
                // one (1 for an equilateral triangle, smaller for slivers).
                const ON_3dPoint p = pm.v[size_t(f[0])], q = pm.v[size_t(f[1])], r = pm.v[size_t(f[2])];
                ON_Circle c;
                if (!c.Create(p, q, r)) {
                    ++flat;
                    continue;
                }
                const double la = q.DistanceTo(r), lb = p.DistanceTo(r), lc = p.DistanceTo(q);
                const double area = ON_CrossProduct(q - p, r - p).Length() / 2;
                const double inr = 2 * area / (la + lb + lc);
                a.out[0].push_back(geometry(new ON_ArcCurve(c)));
                a.out[1].push_back(Value::point(c.Center()));
                a.out[2].push_back(Value::number(2 * inr / c.Radius()));
            }
            if (flat) a.warnings.push_back(tr("%1 faces have no area: no circle.", flat));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.edge_kinds", QT_TRANSLATE_NOOP("DNURBS", "Mesh Edge Kinds"));
        k.inputs = {meshIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Naked Edges"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Interior Edges"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Non-Manifold Edges"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!polyArg(a.in[0], pm, error)) return false;
            const PolyEdges e = polyEdges(pm);
            for (size_t i = 0; i < e.ends.size(); ++i) {
                const size_t n = e.faces[i].size();
                const Value line = geometry(new ON_LineCurve(ON_Line(pm.v[size_t(e.ends[i].first)], pm.v[size_t(e.ends[i].second)])));
                a.out[n == 1 ? 0 : n == 2 ? 1 : 2].push_back(line);
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.closest_point", QT_TRANSLATE_NOOP("DNURBS", "Mesh Closest Point"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Point"), Type::Point, point(0, 0, 0)), meshIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Point"), Type::Point), out(QT_TRANSLATE_NOOP("DNURBS", "Index"), Type::Integer), out(QT_TRANSLATE_NOOP("DNURBS", "Parameter"), Type::Text), out(QT_TRANSLATE_NOOP("DNURBS", "Distance"), Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[1], error);
            if (!m) return false;
            const auto t = treeOf(*a.in[1][0].asGeometry(), *m);
            const ON_3dPoint p = pointOf(a.in[0]);
            const auto hit = t->tree.nearest(p);
            if (hit.triangle < 0) {
                error = tr("No closest point.");
                return false;
            }
            const auto& tri = t->tree.triangles()[size_t(hit.triangle)];
            const auto w3 = barycentric(hit.point, tri[0], tri[1], tri[2]);
            std::array<double, 4> w{0, 0, 0, 0};
            if (t->half[size_t(hit.triangle)] == 0) w = {w3[0], w3[1], w3[2], 0};
            else w = {w3[0], 0, w3[1], w3[2]};
            const int f = t->face[size_t(hit.triangle)];
            a.out[0].push_back(Value::point(hit.point));
            a.out[1].push_back(Value::integer(f));
            a.out[2].push_back(Value::text(parameterText(f, w)));
            a.out[3].push_back(Value::number(hit.distance));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.eval", QT_TRANSLATE_NOOP("DNURBS", "Mesh Eval"));
        k.inputs = {meshIn(), in(QT_TRANSLATE_NOOP("DNURBS", "Parameter"), Type::Text, text("0:0.25,0.25,0.25,0.25"))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Point"), Type::Point), out(QT_TRANSLATE_NOOP("DNURBS", "Normal"), Type::Vector), out(QT_TRANSLATE_NOOP("DNURBS", "Colour"), Type::Colour)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            int f = 0;
            std::array<double, 4> w;
            if (!readParameter(words(a.in[1]), f, w)) {
                error = tr("A mesh parameter is a face index and four weights, like 3:0.2,0.3,0.5,0 (Mesh Closest Point gives them).");
                return false;
            }
            if (f < 0 || f >= m->m_F.Count()) {
                error = tr("The mesh has no face %1.", f);
                return false;
            }
            const ON_MeshFace& mf = m->m_F[f];
            ON_3dPoint p(0, 0, 0);
            ON_3dVector n(0, 0, 0);
            std::vector<std::pair<double, ON_Color>> cs;
            const bool normals = m->m_N.Count() == m->m_V.Count(), colours = m->m_C.Count() == m->m_V.Count();
            for (int c = 0; c < 4; ++c) {
                if (c == 3 && !mf.IsQuad()) break;
                p += w[size_t(c)] * ON_3dVector(m->Vertex(mf.vi[c]));
                if (normals) n += w[size_t(c)] * ON_3dVector(m->m_N[mf.vi[c]]);
                if (colours) cs.push_back({w[size_t(c)], m->m_C[mf.vi[c]]});
            }
            if (!normals || !n.Unitize()) {
                n = ON_CrossProduct(m->Vertex(mf.vi[2]) - m->Vertex(mf.vi[0]), m->Vertex(mf.vi[mf.IsQuad() ? 3 : 1]) - m->Vertex(mf.vi[1]));
                if (mf.IsQuad()) n = -n;
                if (!mf.IsQuad()) n = ON_CrossProduct(m->Vertex(mf.vi[1]) - m->Vertex(mf.vi[0]), m->Vertex(mf.vi[2]) - m->Vertex(mf.vi[0]));
                n.Unitize();
            }
            a.out[0].push_back(Value::point(p));
            a.out[1].push_back(Value::vector(n));
            if (colours) a.out[2].push_back(Value::colour(blend(cs)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.inclusion", QT_TRANSLATE_NOOP("DNURBS", "Mesh Inclusion"));
        k.inputs = {meshIn(), in(QT_TRANSLATE_NOOP("DNURBS", "Point"), Type::Point, point(0, 0, 0)), in(QT_TRANSLATE_NOOP("DNURBS", "Strict"), Type::Boolean, boolean(false))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Inside"), Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            const auto t = treeOf(*a.in[0][0].asGeometry(), *m);
            const ON_3dPoint p = pointOf(a.in[1]);
            const double tol = tolerance(a.ctx);
            const bool on = t->tree.nearest(p, tol * 2).distance <= tol;
            bool inside = on ? !yes(a.in[2]) : t->tree.winding(p) > 0.5;
            if (!m->IsClosed() && a.item == 0) a.warnings.push_back(tr("The mesh is not closed: inside is a best guess."));
            a.out[0].push_back(Value::boolean(inside));
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- primitives
    {
        NodeKind k = meshKind("mesh.plane", QT_TRANSLATE_NOOP("DNURBS", "Mesh Plane"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Plane"), Type::Plane, plane(ON_Plane::World_xy)), in(QT_TRANSLATE_NOOP("DNURBS", "Width"), Type::Number, num(10)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Height"), Type::Number, num(10)), in(QT_TRANSLATE_NOOP("DNURBS", "Width Count"), Type::Integer, integer(10)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Height Count"), Type::Integer, integer(10))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Area"), Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeOf(a.in[0]);
            double w = 0, h = 0;
            long long nu = 0, nv = 0;
            if (!positiveIn(a.in[1], w, error) || !positiveIn(a.in[2], h, error)) return false;
            if (!countIn(a.in[3], 1, kMaxCount, nu, error) || !countIn(a.in[4], 1, kMaxCount, nv, error)) return false;
            PolyMesh pm;
            for (long long j = 0; j <= nv; ++j)
                for (long long i = 0; i <= nu; ++i) pm.v.push_back(pl.PointAt(-w / 2 + w * double(i) / double(nu), -h / 2 + h * double(j) / double(nv)));
            for (long long j = 0; j < nv; ++j)
                for (long long i = 0; i < nu; ++i) {
                    const int c = int(j * (nu + 1) + i);
                    pm.f.push_back({c, c + 1, c + int(nu) + 2, c + int(nu) + 1});
                }
            pm.resetParents();
            a.out[0].push_back(meshValue(pm));
            a.out[1].push_back(Value::number(w * h));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.sphere", QT_TRANSLATE_NOOP("DNURBS", "Mesh Sphere"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Plane"), Type::Plane, plane(ON_Plane::World_xy)), in(QT_TRANSLATE_NOOP("DNURBS", "Radius"), Type::Number, num(5)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "U Count"), Type::Integer, integer(16)), in(QT_TRANSLATE_NOOP("DNURBS", "V Count"), Type::Integer, integer(8))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeOf(a.in[0]);
            double r = 0;
            long long nu = 0, nv = 0;
            if (!positiveIn(a.in[1], r, error)) return false;
            if (!countIn(a.in[2], 3, kMaxCount, nu, error) || !countIn(a.in[3], 2, kMaxCount, nv, error)) return false;
            PolyMesh pm;
            pm.v.push_back(pl.PointAt(0, 0, -r));  // south pole
            for (long long j = 1; j < nv; ++j) {
                const double phi = -ON_PI / 2 + ON_PI * double(j) / double(nv);
                for (long long i = 0; i < nu; ++i) {
                    const double th = 2 * ON_PI * double(i) / double(nu);
                    pm.v.push_back(pl.PointAt(r * std::cos(phi) * std::cos(th), r * std::cos(phi) * std::sin(th), r * std::sin(phi)));
                }
            }
            const int north = int(pm.v.size());
            pm.v.push_back(pl.PointAt(0, 0, r));
            auto ring = [&](long long j, long long i) { return int(1 + (j - 1) * nu + (i % nu)); };
            for (long long i = 0; i < nu; ++i) pm.f.push_back({0, ring(1, i + 1), ring(1, i)});
            for (long long j = 1; j + 1 < nv; ++j)
                for (long long i = 0; i < nu; ++i) pm.f.push_back({ring(j, i), ring(j, i + 1), ring(j + 1, i + 1), ring(j + 1, i)});
            for (long long i = 0; i < nu; ++i) pm.f.push_back({north, ring(nv - 1, i), ring(nv - 1, i + 1)});
            pm.resetParents();
            a.out[0].push_back(meshValue(pm));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.sphere_quad", QT_TRANSLATE_NOOP("DNURBS", "Quad Sphere"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Plane"), Type::Plane, plane(ON_Plane::World_xy)), in(QT_TRANSLATE_NOOP("DNURBS", "Radius"), Type::Number, num(5)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Count"), Type::Integer, integer(6))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeOf(a.in[0]);
            double r = 0;
            long long n = 0;
            if (!positiveIn(a.in[1], r, error) || !countIn(a.in[2], 1, 300, n, error)) return false;
            // A cube's six sides as n x n grids, each point pushed out onto the sphere; seams welded.
            PolyMesh pm;
            const ON_3dVector axes[3] = {ON_3dVector::XAxis, ON_3dVector::YAxis, ON_3dVector::ZAxis};
            for (int axis = 0; axis < 3; ++axis)
                for (int sign : {-1, 1}) {
                    const ON_3dVector nrm = double(sign) * axes[axis];
                    const ON_3dVector u = axes[(axis + 1) % 3], v = double(sign) * axes[(axis + 2) % 3];
                    const int base = int(pm.v.size());
                    for (long long j = 0; j <= n; ++j)
                        for (long long i = 0; i <= n; ++i) {
                            ON_3dVector d = nrm + (2.0 * double(i) / double(n) - 1) * u + (2.0 * double(j) / double(n) - 1) * v;
                            d.Unitize();
                            pm.v.push_back(pl.PointAt(r * d.x, r * d.y, r * d.z));
                        }
                    for (long long j = 0; j < n; ++j)
                        for (long long i = 0; i < n; ++i) {
                            const int c = base + int(j * (n + 1) + i);
                            pm.f.push_back({c, c + 1, c + int(n) + 2, c + int(n) + 1});
                        }
                }
            pm.resetParents();
            pm = weldPoints(pm, r * 1e-9);
            unifyFaces(pm);
            a.out[0].push_back(meshValue(pm));
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- colours
    {
        NodeKind k = meshKind("mesh.colours", QT_TRANSLATE_NOOP("DNURBS", "Mesh Colours"));
        k.inputs = {meshIn(), whole(QT_TRANSLATE_NOOP("DNURBS", "Colours"), Type::Colour, {Value::colour(ON_Color(255, 128, 0))})};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            ON_Mesh c(*m);
            c.m_C.SetCount(0);
            for (int v = 0; v < c.m_V.Count(); ++v) c.m_C.Append(colourAt(a.in[1], size_t(v)));
            a.out[0].push_back(meshValue(std::move(c)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.vertex_colours", QT_TRANSLATE_NOOP("DNURBS", "Mesh Vertex Colours"));
        k.inputs = {meshIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Colours"), Type::Colour)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            if (m->m_C.Count() != m->m_V.Count()) a.warnings.push_back(tr("The mesh has no colours."));
            else
                for (int v = 0; v < m->m_C.Count(); ++v) a.out[0].push_back(Value::colour(m->m_C[v]));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.spray", QT_TRANSLATE_NOOP("DNURBS", "Mesh Spray"));
        k.inputs = {meshIn(), whole(QT_TRANSLATE_NOOP("DNURBS", "Points"), Type::Point), whole(QT_TRANSLATE_NOOP("DNURBS", "Colours"), Type::Colour)};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            if (a.in[1].empty() || a.in[2].empty()) {
                error = tr("Give at least one point and one colour.");
                return false;
            }
            ON_Mesh c(*m);
            c.m_C.SetCount(0);
            for (int v = 0; v < c.m_V.Count(); ++v) {
                const ON_3dPoint p = c.Vertex(v);
                std::vector<std::pair<double, ON_Color>> wc;
                for (size_t i = 0; i < a.in[1].size(); ++i) {
                    const ON_3dPoint* q = a.in[1][i].asPoint();
                    if (!q) continue;
                    const double d2 = (p - *q) * (p - *q);
                    const ON_Color col = colourAt(a.in[2], i);
                    if (d2 < 1e-24) {
                        wc = {{1, col}};
                        break;
                    }
                    wc.push_back({1 / d2, col});
                }
                c.m_C.Append(blend(wc));
            }
            a.out[0].push_back(meshValue(std::move(c)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.blur", QT_TRANSLATE_NOOP("DNURBS", "Blur Mesh"));
        k.inputs = {meshIn(), in(QT_TRANSLATE_NOOP("DNURBS", "Iterations"), Type::Integer, integer(1))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            long long it = 0;
            if (!countIn(a.in[1], 0, 1000, it, error)) return false;
            if (m->m_C.Count() != m->m_V.Count()) {
                error = tr("The mesh has no colours to blur.");
                return false;
            }
            ON_Mesh c(*m);
            const auto nb = neighbours(c);
            for (long long round = 0; round < it; ++round) {
                ON_SimpleArray<ON_Color> next(c.m_C);
                for (int v = 0; v < c.m_V.Count(); ++v) {
                    std::vector<std::pair<double, ON_Color>> wc{{1, c.m_C[v]}};
                    for (int o : nb[size_t(v)]) wc.push_back({1, c.m_C[o]});
                    next[v] = blend(wc);
                }
                c.m_C = next;
            }
            a.out[0].push_back(meshValue(std::move(c)));
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- editing
    {
        NodeKind k = meshKind("mesh.align_vertices", QT_TRANSLATE_NOOP("DNURBS", "Align Vertices"));
        k.inputs = {meshIn(), in(QT_TRANSLATE_NOOP("DNURBS", "Tolerance"), Type::Number, num(0.01))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Count"), Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            double tol = 0;
            if (!positiveIn(a.in[1], tol, error)) return false;
            ON_Mesh c(*m);
            const int n = c.m_V.Count();
            // Points within the tolerance of each other gathered (a grid of the tolerance's size), each moved to its
            // group's middle; the faces are not changed.
            std::map<std::array<long long, 3>, std::vector<int>> cells;
            for (int v = 0; v < n; ++v) {
                const ON_3dPoint p = c.Vertex(v);
                cells[{(long long)std::floor(p.x / tol), (long long)std::floor(p.y / tol), (long long)std::floor(p.z / tol)}].push_back(v);
            }
            std::vector<int> group(size_t(n), -1);
            std::vector<std::vector<int>> groups;
            for (int v = 0; v < n; ++v) {
                if (group[size_t(v)] >= 0) continue;
                const int g = int(groups.size());
                groups.push_back({v});
                group[size_t(v)] = g;
                for (size_t q = 0; q < groups[size_t(g)].size(); ++q) {
                    const ON_3dPoint p = c.Vertex(groups[size_t(g)][q]);
                    const long long cx = (long long)std::floor(p.x / tol), cy = (long long)std::floor(p.y / tol), cz = (long long)std::floor(p.z / tol);
                    for (long long dx = -1; dx <= 1; ++dx)
                        for (long long dy = -1; dy <= 1; ++dy)
                            for (long long dz = -1; dz <= 1; ++dz) {
                                const auto it = cells.find({cx + dx, cy + dy, cz + dz});
                                if (it == cells.end()) continue;
                                for (int o : it->second)
                                    if (group[size_t(o)] < 0 && c.Vertex(o).DistanceTo(p) <= tol) {
                                        group[size_t(o)] = g;
                                        groups[size_t(g)].push_back(o);
                                    }
                            }
                }
            }
            int moved = 0;
            for (const auto& g : groups) {
                if (g.size() < 2) continue;
                ON_3dPoint mid(0, 0, 0);
                for (int v : g) mid += c.Vertex(v);
                mid /= double(g.size());
                for (int v : g)
                    if (c.Vertex(v) != mid) {
                        c.SetVertex(v, mid);
                        ++moved;
                    }
            }
            c.ComputeFaceNormals();
            setAngleWeightedNormals(c);  // card 39S
            a.out[0].push_back(meshValue(std::move(c)));
            a.out[1].push_back(Value::integer(moved));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.cull_faces", QT_TRANSLATE_NOOP("DNURBS", "Cull Faces"));
        k.inputs = {meshIn(), whole(QT_TRANSLATE_NOOP("DNURBS", "Pattern"), Type::Boolean, boolean(false))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            std::vector<bool> keep(size_t(m->m_F.Count()));
            for (size_t f = 0; f < keep.size(); ++f) keep[f] = !yes({a.in[1][f % a.in[1].size()]});
            a.out[0].push_back(meshValue(subMesh(*m, keep, true)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.delete_faces", QT_TRANSLATE_NOOP("DNURBS", "Delete Faces"));
        k.inputs = {meshIn(), whole(QT_TRANSLATE_NOOP("DNURBS", "Indices"), Type::Integer, integer(0))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            std::vector<bool> keep(size_t(m->m_F.Count()), true);
            for (const Value& v : a.in[1]) {
                const long long i = integerOf({v});
                if (i >= 0 && i < (long long)keep.size()) keep[size_t(i)] = false;
            }
            a.out[0].push_back(meshValue(subMesh(*m, keep, true)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    for (bool byPattern : {true, false}) {
        NodeKind k = meshKind(byPattern ? "mesh.cull_vertices" : "mesh.delete_vertices", byPattern ? QT_TRANSLATE_NOOP("DNURBS", "Cull Vertices") : QT_TRANSLATE_NOOP("DNURBS", "Delete Vertices"));
        k.inputs = {meshIn(), byPattern ? whole(QT_TRANSLATE_NOOP("DNURBS", "Pattern"), Type::Boolean, boolean(false)) : whole(QT_TRANSLATE_NOOP("DNURBS", "Indices"), Type::Integer, integer(0)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Shrink"), Type::Boolean, boolean(true))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [byPattern](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            std::vector<bool> gone(size_t(m->m_V.Count()), false);
            if (byPattern)
                for (size_t v = 0; v < gone.size(); ++v) gone[v] = yes({a.in[1][v % a.in[1].size()]});
            else
                for (const Value& v : a.in[1]) {
                    const long long i = integerOf({v});
                    if (i >= 0 && i < (long long)gone.size()) gone[size_t(i)] = true;
                }
            std::vector<bool> keep(size_t(m->m_F.Count()), true);
            for (int f = 0; f < m->m_F.Count(); ++f)
                for (int c = 0; c < 4; ++c) keep[size_t(f)] = keep[size_t(f)] && !gone[size_t(m->m_F[f].vi[c])];
            a.out[0].push_back(meshValue(subMesh(*m, keep, yes(a.in[2]))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.disjoint", QT_TRANSLATE_NOOP("DNURBS", "Disjoint Mesh"));
        k.inputs = {meshIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Meshes"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            // Pieces: faces joined through shared points (points at one place count as one).
            const int nv = m->m_V.Count();
            std::vector<int> root(static_cast<size_t>(nv));
            std::iota(root.begin(), root.end(), 0);
            std::function<int(int)> find = [&](int x) { return root[size_t(x)] == x ? x : root[size_t(x)] = find(root[size_t(x)]); };
            auto join = [&](int x, int y) { root[size_t(find(x))] = find(y); };
            std::map<std::array<float, 3>, int> at;
            for (int v = 0; v < nv; ++v) {
                const ON_3fPoint& p = m->m_V[v];
                const auto it = at.emplace(std::array<float, 3>{p.x, p.y, p.z}, v);
                if (!it.second) join(v, it.first->second);
            }
            for (int f = 0; f < m->m_F.Count(); ++f)
                for (int c = 1; c < 4; ++c) join(m->m_F[f].vi[0], m->m_F[f].vi[c]);
            std::map<int, std::vector<bool>> pieces;
            for (int f = 0; f < m->m_F.Count(); ++f) {
                auto& keep = pieces[find(m->m_F[f].vi[0])];
                if (keep.empty()) keep.assign(size_t(m->m_F.Count()), false);
                keep[size_t(f)] = true;
            }
            for (const auto& [r, keep] : pieces) a.out[0].push_back(meshValue(subMesh(*m, keep, true)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.unify", QT_TRANSLATE_NOOP("DNURBS", "Unify Normals"));
        k.inputs = {meshIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Count"), Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!polyArg(a.in[0], pm, error)) return false;
            const int n = unifyFaces(pm);
            a.out[0].push_back(meshValue(pm));
            a.out[1].push_back(Value::integer(n));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.split_plane", QT_TRANSLATE_NOOP("DNURBS", "Split Mesh by Plane"));
        k.inputs = {meshIn(), in(QT_TRANSLATE_NOOP("DNURBS", "Plane"), Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Above"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Below"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm, up, down;
            if (!polyArg(a.in[0], pm, error)) return false;
            splitByPlane(pm, planeOf(a.in[1]), up, down);
            if (!up.f.empty()) a.out[0].push_back(meshValue(up));
            if (!down.f.empty()) a.out[1].push_back(meshValue(down));
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- meshing surfaces
    {
        NodeKind k = meshKind("mesh.from_brep", QT_TRANSLATE_NOOP("DNURBS", "Mesh Brep"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Geometry"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "Density"), Type::Integer, integer(1)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Max Angle"), Type::Number, num(0)), in(QT_TRANSLATE_NOOP("DNURBS", "Max Deviation"), Type::Number, num(0)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Min Edge"), Type::Number, num(0)), in(QT_TRANSLATE_NOOP("DNURBS", "Max Edge"), Type::Number, num(0))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepOf(a.in[0], keep);
            if (!b) {
                error = tr("Needs a surface or polysurface.");
                return false;
            }
            const long long density = integerOf(a.in[1]);
            if (density < 0 || density > 2) {  // N-G2: say which input
                error = tr("Density must be 0 (coarse), 1 (medium) or 2 (fine); got %1.", (int)density);
                return false;
            }
            MeshSettings s = meshQuality(*b, int(density));
            const double ang = number(a.in[2]), dev = number(a.in[3]), mn = number(a.in[4]), mx = number(a.in[5]);
            if (ang > 0) s.maxAngle = ang;
            if (dev > 0) s.maxDeviation = dev;
            if (mn > 0) s.minEdge = mn;
            if (mx > 0) s.maxEdge = mx;
            int lost = 0;
            ON_Mesh m = closedMesh(*b, s, &lost);
            if (m.m_F.Count() == 0) {
                error = tr("The surface could not be meshed.");
                return false;
            }
            if (lost) a.warnings.push_back(tr("%1 edge pieces could not be followed exactly.", lost));
            a.out[0].push_back(meshValue(std::move(m)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.simple", QT_TRANSLATE_NOOP("DNURBS", "Simple Mesh"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Geometry"), Type::Geometry)};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepOf(a.in[0], keep);
            if (!b) {
                error = tr("Needs a surface or polysurface.");
                return false;
            }
            // Flat faces as few triangles as their outlines allow; curved ones (if any) mesh the whole thing coarsely.
            PolyMesh pm;
            const double tol = tolerance(a.ctx);
            bool curved = false;
            for (int fi = 0; fi < b->m_F.Count() && !curved; ++fi) {
                const ON_BrepFace& face = b->m_F[fi];
                ON_Plane fp;
                if (!face.IsPlanar(&fp, tol)) {
                    curved = true;
                    break;
                }
                std::vector<std::vector<ON_2dPoint>> loops;
                std::vector<std::vector<ON_3dPoint>> loops3;
                for (int li = 0; li < face.LoopCount(); ++li) {
                    const ON_BrepLoop* loop = face.Loop(li);
                    std::vector<ON_3dPoint> pts;
                    for (int ti = 0; ti < loop->TrimCount(); ++ti) {
                        const ON_BrepTrim* trim = loop->Trim(ti);
                        const ON_Curve* tc = trim ? trim->TrimCurveOf() : nullptr;
                        if (!tc) continue;
                        const int steps = tc->IsLinear() ? 1 : 16;
                        for (int s = 0; s < steps; ++s) {
                            const ON_3dPoint uv = tc->PointAt(tc->Domain().ParameterAt(double(s) / steps));
                            pts.push_back(face.PointAt(uv.x, uv.y));
                        }
                    }
                    std::vector<ON_2dPoint> flat;
                    for (const ON_3dPoint& p : pts) {
                        double u = 0, v = 0;
                        fp.ClosestPointTo(p, &u, &v);
                        flat.push_back(ON_2dPoint(u, v));
                    }
                    loops.push_back(std::move(flat));
                    loops3.push_back(std::move(pts));
                }
                if (loops.empty() || loops[0].size() < 3) continue;
                std::vector<ON_2dPoint> used;
                std::vector<std::vector<ON_2dPoint>> holes(loops.begin() + 1, loops.end());
                const auto tris = triangulatePolygon(loops[0], holes, used);
                const int base = int(pm.v.size());
                for (const ON_2dPoint& p : used) pm.v.push_back(fp.PointAt(p.x, p.y));
                ON_3dVector want = face.NormalAt(face.Domain(0).Mid(), face.Domain(1).Mid());
                if (face.m_bRev) want = -want;
                for (const auto& t : tris) {
                    std::vector<int> f{base + t[0], base + t[1], base + t[2]};
                    const ON_3dVector n = ON_CrossProduct(pm.v[size_t(f[1])] - pm.v[size_t(f[0])], pm.v[size_t(f[2])] - pm.v[size_t(f[0])]);
                    if (n * want < 0) std::swap(f[1], f[2]);
                    pm.f.push_back(f);
                }
            }
            if (curved) {
                ON_Mesh m = closedMesh(*b, meshQuality(*b, 0));
                a.warnings.push_back(tr("Some faces are curved: meshed coarsely instead."));
                a.out[0].push_back(meshValue(std::move(m)));
                return true;
            }
            pm.resetParents();
            pm = weldPoints(pm, tol);
            pm.compact();
            a.out[0].push_back(meshValue(pm));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.surface_uv", QT_TRANSLATE_NOOP("DNURBS", "Mesh Surface"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Surface"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "U Count"), Type::Integer, integer(10)), in(QT_TRANSLATE_NOOP("DNURBS", "V Count"), Type::Integer, integer(10))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepOf(a.in[0], keep);
            const ON_Surface* s = b && b->m_F.Count() >= 1 ? static_cast<const ON_Surface*>(&b->m_F[0]) : nullptr;
            if (!s) {
                error = tr("Needs a surface.");
                return false;
            }
            long long nu = 0, nv = 0;
            if (!countIn(a.in[1], 1, kMaxCount, nu, error) || !countIn(a.in[2], 1, kMaxCount, nv, error)) return false;
            if (b->m_F.Count() > 1) a.warnings.push_back(tr("Only the first face is meshed."));
            PolyMesh pm;
            for (long long j = 0; j <= nv; ++j)
                for (long long i = 0; i <= nu; ++i)
                    pm.v.push_back(s->PointAt(s->Domain(0).ParameterAt(double(i) / double(nu)), s->Domain(1).ParameterAt(double(j) / double(nv))));
            for (long long j = 0; j < nv; ++j)
                for (long long i = 0; i < nu; ++i) {
                    const int c = int(j * (nu + 1) + i);
                    pm.f.push_back({c, c + 1, c + int(nu) + 2, c + int(nu) + 1});
                }
            pm.resetParents();
            a.out[0].push_back(meshValue(meshFromPoly(pm)));  // points kept apart at a seam (u and v run on)
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- rays
    {
        NodeKind k = meshKind("mesh.exposure", QT_TRANSLATE_NOOP("DNURBS", "Exposure"));
        k.inputs = {meshIn(), maybe(whole(QT_TRANSLATE_NOOP("DNURBS", "Obstructions"), Type::Geometry)), whole(QT_TRANSLATE_NOOP("DNURBS", "Rays"), Type::Vector, vector(0, 0, -1)),
                    maybe(whole(QT_TRANSLATE_NOOP("DNURBS", "Energy"), Type::Number)), in(QT_TRANSLATE_NOOP("DNURBS", "Lambert"), Type::Boolean, boolean(true))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Exposure"), Type::Number), out(QT_TRANSLATE_NOOP("DNURBS", "Min"), Type::Number), out(QT_TRANSLATE_NOOP("DNURBS", "Max"), Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = meshArg(a.in[0], error);
            if (!m) return false;
            const auto rays = unitVectors(a.in[2]);
            if (rays.empty()) {
                error = tr("Give at least one ray direction.");
                return false;
            }
            std::vector<const ON_Mesh*> blocks = meshesIn(a.in[1]);
            blocks.push_back(m);  // the shape shades itself too
            const TriangleTree tree = treeOfMeshes(blocks);
            ON_Mesh shape(*m);
            if (!shape.HasVertexNormals()) shape.ComputeVertexNormals();
            const double eps = std::max(m->BoundingBox().Diagonal().Length(), 1e-9) * 1e-6;
            double lo = 1e300, hi = -1e300;
            const bool lambert = yes(a.in[4]);
            for (int v = 0; v < shape.m_V.Count(); ++v) {
                if (v % 64 == 0 && a.ctx.progress && !a.ctx.progress("Exposure", double(v) / shape.m_V.Count())) {
                    error = tr("Stopped.");
                    return false;
                }
                const ON_3dPoint p = shape.Vertex(v);
                const ON_3dVector n(shape.m_N[v]);
                double sum = 0;
                for (size_t r = 0; r < rays.size(); ++r) {
                    const ON_3dVector toSource = -rays[r];
                    const double facing = n * toSource;
                    if (facing <= 0) continue;  // the ray comes from behind the surface
                    double t = 0;
                    if (tree.ray(p + eps * n, toSource, t)) continue;
                    const double e = a.in[3].empty() ? 1.0 : number({a.in[3][r % a.in[3].size()]});
                    sum += lambert ? e * facing : e;
                }
                lo = std::min(lo, sum), hi = std::max(hi, sum);
                a.out[0].push_back(Value::number(sum));
            }
            a.out[1].push_back(Value::number(lo));
            a.out[2].push_back(Value::number(hi));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.occlusion", QT_TRANSLATE_NOOP("DNURBS", "Occlusion"));
        k.inputs = {whole(QT_TRANSLATE_NOOP("DNURBS", "Samples"), Type::Point), whole(QT_TRANSLATE_NOOP("DNURBS", "Obstructions"), Type::Geometry), whole(QT_TRANSLATE_NOOP("DNURBS", "Rays"), Type::Vector, vector(0, 0, 1))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Hits"), Type::Integer), out(QT_TRANSLATE_NOOP("DNURBS", "Occlusion"), Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto blocks = meshesIn(a.in[1]);
            const auto rays = unitVectors(a.in[2]);
            if (blocks.empty() || rays.empty()) {
                error = tr("Give meshes to block the rays and at least one ray direction.");
                return false;
            }
            const TriangleTree tree = treeOfMeshes(blocks);
            for (const Value& s : a.in[0]) {
                const ON_3dPoint* p = s.asPoint();
                if (!p) continue;
                int hits = 0;
                for (const ON_3dVector& r : rays) {
                    double t = 0;
                    if (tree.ray(*p, r, t) && t > 1e-9) ++hits;
                }
                a.out[0].push_back(Value::integer(hits));
                a.out[1].push_back(Value::number(double(hits) / double(rays.size())));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.shadow", QT_TRANSLATE_NOOP("DNURBS", "Mesh Shadow"));
        k.inputs = {meshIn(), in(QT_TRANSLATE_NOOP("DNURBS", "Light"), Type::Vector, vector(-1, -1, -2)), in(QT_TRANSLATE_NOOP("DNURBS", "Plane"), Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Outlines"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!polyArg(a.in[0], pm, error)) return false;
            ON_3dVector light = vectorOf(a.in[1]);
            const ON_Plane pl = planeOf(a.in[2]);
            if (!light.Unitize() || std::abs(light * pl.zaxis) < 1e-9) {
                error = tr("The light must not run along the plane.");
                return false;
            }
            // The outline seen from the light: sides between a lit face and an unlit one, and open sides of lit faces,
            // carried along the light onto the plane.
            const PolyEdges e = polyEdges(pm);
            std::vector<bool> lit(pm.f.size());
            for (size_t f = 0; f < pm.f.size(); ++f) lit[f] = faceNormalOf(pm, int(f)) * light < 0;
            std::vector<std::pair<int, int>> segs;
            for (size_t i = 0; i < e.ends.size(); ++i) {
                int litCount = 0;
                for (int f : e.faces[i]) litCount += lit[size_t(f)] ? 1 : 0;
                if (litCount > 0 && litCount < int(e.faces[i].size())) segs.push_back(e.ends[i]);
                else if (e.faces[i].size() == 1 && litCount == 1) segs.push_back(e.ends[i]);
            }
            auto onPlane = [&](const ON_3dPoint& p) {
                const double t = -pl.plane_equation.ValueAt(p) / (pl.zaxis * light);
                return p + t * light;
            };
            for (const auto& c : chains(segs)) {
                std::vector<ON_3dPoint> pts;
                for (int v : c) pts.push_back(onPlane(pm.v[size_t(v)]));
                const bool closed = c.size() > 3 && c.front() == c.back();
                if (closed) pts.pop_back();
                a.out[0].push_back(polylineValue(pts, closed));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- remeshing
    {
        NodeKind k = meshKind("mesh.tri_remesh", QT_TRANSLATE_NOOP("DNURBS", "Even Triangles"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Geometry"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "Length"), Type::Number, num(0)), in(QT_TRANSLATE_NOOP("DNURBS", "Iterations"), Type::Integer, integer(5))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Dual"), Type::Geometry)};
        k.outputs[1].aside = true;  // card 39P: the dual lies over the triangles, drawn with them it hid them
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[0]);
            const ON_Mesh base = g ? meshForRemesh(*g) : ON_Mesh();
            if (base.m_F.Count() == 0) {
                error = tr("Needs a mesh, surface, polysurface or SubD.");
                return false;
            }
            long long rounds = 0;
            if (!countIn(a.in[2], 1, 100, rounds, error)) return false;
            double len = number(a.in[1]);
            if (!(len > 0)) {
                double sum = 0;
                int n = 0;
                for (int f = 0; f < base.m_F.Count(); ++f) {
                    const ON_MeshFace& mf = base.m_F[f];
                    sum += base.Vertex(mf.vi[0]).DistanceTo(base.Vertex(mf.vi[1])), ++n;
                }
                len = n ? sum / n : 1;
            }
            const double area = std::max(polyFromMesh(base).f.empty() ? 0.0 : base.BoundingBox().Diagonal().Length(), 1e-9);
            if (area * area / (len * len) > 4e6) {
                error = tr("That length would make too many triangles: use a longer one.");
                return false;
            }
            const TriangleTree tree(trianglesOfMeshes({&base}));
            IsoRemeshSettings s;
            s.length = len;
            s.rounds = int(rounds);
            s.project = [&tree](const ON_3dPoint& p) { return tree.nearest(p).point; };
            const auto progress = [&a](double f) { return !a.ctx.progress || a.ctx.progress("Even Triangles", f); };
            ON_Mesh m = isotropicRemesh(base, s, progress);
            if (m.m_F.Count() == 0) {
                error = tr("Stopped.");
                return false;
            }
            a.out[1].push_back(meshValue(dualMesh(polyFromMesh(m))));
            a.out[0].push_back(meshValue(std::move(m)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.quad_remesh", QT_TRANSLATE_NOOP("DNURBS", "Quad Remesh"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Geometry"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "Target Count"), Type::Integer, integer(2000)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Adaptive Size"), Type::Number, num(50)), in(QT_TRANSLATE_NOOP("DNURBS", "Hard Edges"), Type::Boolean, boolean(true)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Symmetry"), Type::Integer, integer(0))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[0]);
            const ON_Mesh base = g ? meshForRemesh(*g) : ON_Mesh();
            if (base.m_F.Count() == 0) {
                error = tr("Needs a mesh, surface, polysurface or SubD.");
                return false;
            }
            long long target = 0, sym = 0;
            if (!countIn(a.in[1], 10, 200000, target, error) || !countIn(a.in[4], 0, 3, sym, error)) return false;
            QuadRemeshSettings s;
            s.targetQuads = int(target);
            s.adaptiveSize = std::clamp(number(a.in[2]), 0.0, 100.0);
            s.detectHardEdges = yes(a.in[3]);
            s.symmetry = int(sym);
            s.outputSubD = false;
            const auto progress = [&a](double f) { return !a.ctx.progress || a.ctx.progress("Quad Remesh", f); };
            const QuadRemeshResult r = quadRemesh(base, s, progress);
            if (!r.ok) {
                error = r.why.empty() ? tr("The mesh could not be remeshed.") : r.why;
                return false;
            }
            if (!r.note.empty()) a.warnings.push_back(r.note);
            a.out[0].push_back(meshValue(quadRemeshMesh(r)));
            return true;
        };
        ks.push_back(std::move(k));
    }

    {
        // Card FIT-A (docs/commands/fit_to_reference.md): ExtractFeatureLines' core as a node.
        NodeKind k = meshKind("mesh.feature_lines", QT_TRANSLATE_NOOP("DNURBS", "Feature Lines"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Geometry"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "Angle"), Type::Number, num(30)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Contrast"), Type::Number, num(2)), in(QT_TRANSLATE_NOOP("DNURBS", "Ridges"), Type::Boolean, boolean(true)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Symmetry"), Type::Integer, integer(0))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Curves"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Kind"), Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[0]);
            const ON_Mesh base = !g ? ON_Mesh() : ON_Mesh::Cast(g) ? *ON_Mesh::Cast(g) : meshForRemesh(*g);
            if (base.m_F.Count() == 0) {
                error = tr("Needs a mesh, surface, polysurface or SubD.");
                return false;
            }
            long long sym = 0;
            if (!countIn(a.in[4], 0, 3, sym, error)) return false;
            FeatureLineSettings s;
            s.angle = std::clamp(number(a.in[1]), 1.0, 179.0);
            s.contrast = std::max(0.0, number(a.in[2]));
            s.ridges = yes(a.in[3]);
            s.symmetryAxis = int(sym) - 1;  // 0 none, 1 x, 2 y, 3 z
            const FeatureLineResult r = extractFeatureLines(base, s);
            for (const FeatureLine& L : r.lines)
                if (auto c = featureCurve(L, 0.002 * r.diagonal)) {
                    a.out[0].push_back(geometry(std::move(c)));
                    a.out[1].push_back(Value::text(featureKindName(L.kind)));
                }
            if (r.lines.empty() && !r.why.empty()) a.warnings.push_back(r.why);
            return true;
        };
        ks.push_back(std::move(k));
    }

    const std::vector<std::pair<const char*, const char*>> said = {
        {"mesh.deconstruct_face", QT_TRANSLATE_NOOP("DNURBS", "A face's corner indices (a triangle repeats its last as D)")},
        {"mesh.quad_face", QT_TRANSLATE_NOOP("DNURBS", "A four-cornered face from point indices, for Construct Mesh")},
        {"mesh.triangle_face", QT_TRANSLATE_NOOP("DNURBS", "A three-cornered face from point indices, for Construct Mesh")},
        {"mesh.face_boundaries", QT_TRANSLATE_NOOP("DNURBS", "Each face's outline as a closed polyline")},
        {"mesh.face_circles", QT_TRANSLATE_NOOP("DNURBS", "The circle through each face's first three corners, and how well shaped it is (1 equilateral)")},
        {"mesh.edge_kinds", QT_TRANSLATE_NOOP("DNURBS", "A mesh's edges sorted: open, between two faces, shared by more")},
        {"mesh.closest_point", QT_TRANSLATE_NOOP("DNURBS", "The nearest point on a mesh, its face and its mesh parameter")},
        {"mesh.eval", QT_TRANSLATE_NOOP("DNURBS", "The point, normal and colour at a mesh parameter")},
        {"mesh.inclusion", QT_TRANSLATE_NOOP("DNURBS", "Whether a point lies inside a closed mesh")},
        {"mesh.plane", QT_TRANSLATE_NOOP("DNURBS", "A flat grid of quads centred on a plane")},
        {"mesh.sphere", QT_TRANSLATE_NOOP("DNURBS", "A sphere of quads in rings, with triangles at the poles")},
        {"mesh.sphere_quad", QT_TRANSLATE_NOOP("DNURBS", "A sphere of quads blown up from a cube, no poles")},
        {"mesh.colours", QT_TRANSLATE_NOOP("DNURBS", "Gives the mesh's points colours, the list repeating")},
        {"mesh.vertex_colours", QT_TRANSLATE_NOOP("DNURBS", "The colours of a mesh's points")},
        {"mesh.spray", QT_TRANSLATE_NOOP("DNURBS", "Colours a mesh from coloured points, nearer points counting more")},
        {"mesh.blur", QT_TRANSLATE_NOOP("DNURBS", "Blends each point's colour with its neighbours'")},
        {"mesh.align_vertices", QT_TRANSLATE_NOOP("DNURBS", "Moves points that lie within the tolerance of each other to one place")},
        {"mesh.cull_faces", QT_TRANSLATE_NOOP("DNURBS", "Removes the faces where the pattern says yes")},
        {"mesh.cull_vertices", QT_TRANSLATE_NOOP("DNURBS", "Removes the points where the pattern says yes, with their faces")},
        {"mesh.delete_faces", QT_TRANSLATE_NOOP("DNURBS", "Removes the faces with these indices")},
        {"mesh.delete_vertices", QT_TRANSLATE_NOOP("DNURBS", "Removes the points with these indices, with their faces")},
        {"mesh.disjoint", QT_TRANSLATE_NOOP("DNURBS", "Splits a mesh into its separate pieces")},
        {"mesh.unify", QT_TRANSLATE_NOOP("DNURBS", "Turns faces to agree with their neighbours, closed pieces facing out")},
        {"mesh.split_plane", QT_TRANSLATE_NOOP("DNURBS", "Cuts a mesh with a plane into the part above and the part below")},
        {"mesh.from_brep", QT_TRANSLATE_NOOP("DNURBS", "Meshes surfaces and polysurfaces: density 0 coarse, 1 medium, 2 fine, or your own limits")},
        {"mesh.simple", QT_TRANSLATE_NOOP("DNURBS", "Meshes flat faces with as few triangles as their outlines allow")},
        {"mesh.surface_uv", QT_TRANSLATE_NOOP("DNURBS", "A grid of quads over a surface's parameters")},
        {"mesh.exposure", QT_TRANSLATE_NOOP("DNURBS", "How much of the rays' energy reaches each point of the mesh, with shading")},
        {"mesh.occlusion", QT_TRANSLATE_NOOP("DNURBS", "How many rays from each point are blocked by the meshes")},
        {"mesh.shadow", QT_TRANSLATE_NOOP("DNURBS", "The outline of a mesh's shadow on a plane")},
        {"mesh.tri_remesh", QT_TRANSLATE_NOOP("DNURBS", "A mesh of near-equilateral triangles of one length, and its dual")},
        {"mesh.quad_remesh", QT_TRANSLATE_NOOP("DNURBS", "A tidy quad mesh of the geometry (QuadRemesh's core)")},
        {"mesh.feature_lines", QT_TRANSLATE_NOOP("DNURBS", "A reference mesh's sharp edges, ridges and valleys as clean curves (Symmetry 0 none, 1 x, 2 y, 3 z)")},
    };
    for (const auto& [key, line] : said) addKindDescription(key, line);
    return ks;
}

[[maybe_unused]] const bool added = addKindSource(meshMoreKinds);

}  // namespace

}  // namespace dn::nodes::kindlib
