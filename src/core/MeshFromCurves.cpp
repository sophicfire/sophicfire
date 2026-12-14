// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshFromCurves.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>

#include "core/MeshEditing.h"
#include "core/MeshWeld.h"
#include "core/Meshing.h"

namespace dn {

namespace {

// The plane that fits a loop: Newell's normal through the corners' centre.
ON_Plane loopPlane(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector n = ON_3dVector::ZeroVector;
    ON_3dPoint c = ON_3dPoint::Origin;
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_3dPoint &a = p[i], &b = p[(i + 1) % p.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
        c += a;
    }
    c /= double(std::max<size_t>(p.size(), 1));
    if (!n.Unitize()) return ON_Plane::UnsetPlane;
    return ON_Plane(c, n);
}

ON_2dPoint inPlane(const ON_Plane& pl, const ON_3dPoint& p)
{
    double u = 0, v = 0;
    pl.ClosestPointTo(p, &u, &v);
    return ON_2dPoint(u, v);
}

double area2(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) a += p[i].x * p[(i + 1) % p.size()].y - p[(i + 1) % p.size()].x * p[i].y;
    return a;
}

bool insidePolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& q)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const ON_2dPoint &a = poly[i], &b = poly[j];
        if ((a.y > q.y) != (b.y > q.y) && q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

// Faces turned to agree with each other, then the whole mesh turned to face along `up` where most of it can.
void orient(ON_Mesh& m, const ON_3dVector& up)
{
    freshNormals(m);
    unifyMeshNormals(m);
    double along = 0;
    for (int f = 0; f < m.m_F.Count(); ++f) along += faceNormal(m, f) * up;
    if (along < 0) m.Flip();
    freshNormals(m);
}

}  // namespace

std::vector<ON_Mesh> meshPolylines(const std::vector<std::vector<ON_3dPoint>>& loopsIn, const ON_3dVector& up, double tolerance,
                                   int* skipped)
{
    if (skipped) *skipped = 0;
    struct Loop {
        std::vector<ON_3dPoint> pts;
        ON_Plane plane;
        std::vector<ON_2dPoint> flat;  // in its own plane
        double size = 0, area = 0;
        int parent = -1, depth = 0;
    };
    std::vector<Loop> loops;
    for (auto pts : loopsIn) {
        // Drop corners repeated one after another, and the closing one.
        std::vector<ON_3dPoint> clean;
        for (const ON_3dPoint& p : pts)
            if (clean.empty() || clean.back().DistanceTo(p) > tolerance) clean.push_back(p);
        while (clean.size() > 1 && clean.front().DistanceTo(clean.back()) <= tolerance) clean.pop_back();
        Loop l;
        l.pts = clean;
        l.plane = clean.size() >= 3 ? loopPlane(clean) : ON_Plane::UnsetPlane;
        if (!l.plane.IsValid()) {
            if (skipped) ++*skipped;
            continue;
        }
        for (const ON_3dPoint& p : clean) l.flat.push_back(inPlane(l.plane, p));
        l.area = std::abs(area2(l.flat)) / 2;
        ON_BoundingBox bb;
        for (const ON_3dPoint& p : clean) bb.Set(p, true);
        l.size = bb.Diagonal().Length();
        if (!(l.area > tolerance * tolerance)) {
            if (skipped) ++*skipped;
            continue;
        }
        loops.push_back(std::move(l));
    }
    // Which loop lies in which: the smallest one holding it all (seen from that one's plane, close to it).
    auto holds = [&](const Loop& a, const Loop& b) {
        if (&a == &b || b.area >= a.area) return false;
        const double near = std::max(tolerance * 10, 0.05 * a.size);
        for (const ON_3dPoint& p : b.pts) {
            if (std::abs(a.plane.DistanceTo(p)) > near) return false;
            if (!insidePolygon(a.flat, inPlane(a.plane, p))) return false;
        }
        return true;
    };
    for (size_t i = 0; i < loops.size(); ++i) {
        for (size_t j = 0; j < loops.size(); ++j)
            if (i != j && holds(loops[j], loops[i]) && (loops[i].parent < 0 || loops[j].area < loops[size_t(loops[i].parent)].area))
                loops[i].parent = int(j);
    }
    for (Loop& l : loops) {
        int d = 0;
        for (int p = l.parent; p >= 0 && d <= int(loops.size()); p = loops[size_t(p)].parent) ++d;
        l.depth = d;
    }
    std::vector<ON_Mesh> out;
    for (size_t i = 0; i < loops.size(); ++i) {
        const Loop& outer = loops[i];
        if (outer.depth % 2) continue;
        ON_Plane pl = outer.plane;
        if (pl.zaxis * up < 0) pl.Flip();
        // Corners as seen in that plane, each with where it is.
        std::vector<ON_3dPoint> where;
        auto flat = [&](const std::vector<ON_3dPoint>& pts) {
            std::vector<ON_2dPoint> f;
            for (const ON_3dPoint& p : pts) {
                f.push_back(inPlane(pl, p));
                where.push_back(p);
            }
            return f;
        };
        std::vector<ON_2dPoint> o = flat(outer.pts);
        std::vector<std::vector<ON_2dPoint>> holes;
        for (size_t j = 0; j < loops.size(); ++j)
            if (loops[j].parent == int(i)) holes.push_back(flat(loops[j].pts));
        std::vector<ON_2dPoint> all = o;
        for (const auto& h : holes) all.insert(all.end(), h.begin(), h.end());
        std::vector<ON_2dPoint> used;
        const auto tris = triangulatePolygon(o, holes, used);
        if (tris.empty()) {
            if (skipped) ++*skipped;
            continue;
        }
        // The triangulation's corners are copies of the loops' ones: find each again by place.
        std::map<std::pair<double, double>, int> index;
        for (size_t k = 0; k < all.size(); ++k) index.emplace(std::make_pair(all[k].x, all[k].y), int(k));
        ON_Mesh m;
        std::vector<int> vertexOf(where.size(), -1);
        auto vertex = [&](int k) {
            const auto it = index.find({used[size_t(k)].x, used[size_t(k)].y});
            const int src = it == index.end() ? 0 : it->second;
            int& v = vertexOf[size_t(src)];
            if (v < 0) {
                v = m.m_V.Count();
                m.SetVertex(v, where[size_t(src)]);
            }
            return v;
        };
        for (const auto& t : tris) {
            const int a = vertex(t[0]), b = vertex(t[1]), c = vertex(t[2]);
            if (a == b || b == c || a == c) continue;
            m.SetTriangle(m.m_F.Count(), a, b, c);
        }
        freshNormals(m);
        if (m.m_F.Count() && m.IsValid()) out.push_back(std::move(m));
        else if (skipped) ++*skipped;
    }
    return out;
}

LinesMesh meshFromLines(const std::vector<ON_Line>& lines, const ON_3dVector& up, double tolerance)
{
    LinesMesh r;
    const size_t n = lines.size();
    // Where each line is cut (parameters 0..1).
    std::vector<std::vector<double>> cuts(n);
    for (size_t i = 0; i < n; ++i) cuts[i] = {0.0, 1.0};
    auto cutAt = [&](size_t i, const ON_3dPoint& p) {
        double t = 0;
        if (!lines[i].ClosestPointTo(p, &t)) return;
        if (t < 0 || t > 1 || lines[i].PointAt(t).DistanceTo(p) > tolerance) return;
        cuts[i].push_back(t);
    };
    for (size_t i = 0; i < n; ++i)
        for (size_t j = 0; j < n; ++j) {
            if (i == j) continue;
            cutAt(i, lines[j].from);
            cutAt(i, lines[j].to);
            if (j < i) continue;
            double a = 0, b = 0;
            ON_3dVector ti = lines[i].Tangent(), tj = lines[j].Tangent();
            if (std::abs(ti * tj) > 0.99999) continue;  // parallel: only ends touching (above)
            if (ON_IntersectLineLine(lines[i], lines[j], &a, &b, tolerance, true) &&
                lines[i].PointAt(a).DistanceTo(lines[j].PointAt(b)) <= tolerance) {
                cuts[i].push_back(a);
                cuts[j].push_back(b);
            }
        }
    // Nodes: points within the tolerance are one.
    std::vector<ON_3dPoint> nodes;
    std::map<std::tuple<long long, long long, long long>, std::vector<int>> grid;
    const double cell = std::max(tolerance * 4, 1e-9);
    auto node = [&](const ON_3dPoint& p) {
        const long long gx = (long long)std::floor(p.x / cell), gy = (long long)std::floor(p.y / cell), gz = (long long)std::floor(p.z / cell);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    auto it = grid.find({gx + dx, gy + dy, gz + dz});
                    if (it == grid.end()) continue;
                    for (int k : it->second)
                        if (nodes[size_t(k)].DistanceTo(p) <= tolerance) return k;
                }
        nodes.push_back(p);
        grid[{gx, gy, gz}].push_back(int(nodes.size()) - 1);
        return int(nodes.size()) - 1;
    };
    // Pieces: node pairs, each knowing the lines it came from.
    std::map<std::pair<int, int>, std::vector<int>> pieces;
    for (size_t i = 0; i < n; ++i) {
        auto& c = cuts[i];
        std::sort(c.begin(), c.end());
        int prev = -1;
        for (double t : c) {
            const int k = node(lines[i].PointAt(t));
            if (prev >= 0 && k != prev) pieces[{std::min(prev, k), std::max(prev, k)}].push_back(int(i));
            prev = k;
        }
    }
    std::vector<std::set<int>> adj(nodes.size());
    for (const auto& [e, src] : pieces) adj[size_t(e.first)].insert(e.second), adj[size_t(e.second)].insert(e.first);
    auto joined = [&](int a, int b) { return adj[size_t(a)].count(b) != 0; };
    // A face is kept when no other node lies inside it (a line's end or crossing there).
    auto clear = [&](const std::vector<int>& face) {
        std::vector<ON_3dPoint> p;
        for (int k : face) p.push_back(nodes[size_t(k)]);
        const ON_Plane pl = loopPlane(p);
        if (!pl.IsValid()) return false;
        std::vector<ON_2dPoint> f;
        for (const ON_3dPoint& q : p) f.push_back(inPlane(pl, q));
        if (std::abs(area2(f)) / 2 <= tolerance * tolerance) return false;
        ON_BoundingBox bb;
        for (const ON_3dPoint& q : p) bb.Set(q, true);
        bb.m_min -= ON_3dVector(tolerance, tolerance, tolerance);
        bb.m_max += ON_3dVector(tolerance, tolerance, tolerance);
        for (size_t k = 0; k < nodes.size(); ++k) {
            if (std::find(face.begin(), face.end(), int(k)) != face.end() || !bb.IsPointIn(nodes[k])) continue;
            if (std::abs(pl.DistanceTo(nodes[k])) > tolerance) continue;
            if (insidePolygon(f, inPlane(pl, nodes[k]))) return false;
        }
        return true;
    };
    std::vector<std::vector<int>> faces, quads;
    std::set<std::vector<int>> seen;
    for (size_t u = 0; u < nodes.size(); ++u)
        for (int v : adj[u]) {
            if (v <= int(u)) continue;
            // Triangles u < v < w.
            for (int w : adj[size_t(v)])
                if (w > v && joined(int(u), w) && clear({int(u), v, w})) faces.push_back({int(u), v, w});
            // Quads u-v-x-y with u the smallest corner, no diagonal.
            for (int x : adj[size_t(v)]) {
                if (x == int(u) || x < int(u) || joined(int(u), x)) continue;
                for (int y : adj[size_t(x)]) {
                    if (y == v || y <= int(u) || !joined(y, int(u)) || joined(v, y)) continue;
                    std::vector<int> key{int(u), v, x, y};
                    std::sort(key.begin(), key.end());
                    if (!seen.insert(key).second) continue;
                    if (clear({int(u), v, x, y})) quads.push_back({int(u), v, x, y});
                }
            }
        }
    // Card 39P: a quad round the far side of a corner (four lines with no diagonal, every one of them already the side of
    // two triangles) lies over those triangles: the user's network got one such quad and four edges with three faces. A
    // quad is a face only while each of its edges has fewer than two faces (a square pyramid's base still is one).
    std::map<std::pair<int, int>, int> uses;
    auto edgeKey = [](int a, int b) { return std::make_pair(std::min(a, b), std::max(a, b)); };
    for (const auto& f : faces)
        for (size_t k = 0; k < f.size(); ++k) ++uses[edgeKey(f[k], f[(k + 1) % f.size()])];
    for (const auto& q : quads) {
        bool free = true;
        for (size_t k = 0; k < 4 && free; ++k) free = uses[edgeKey(q[k], q[(k + 1) % 4])] < 2;
        if (!free) continue;
        for (size_t k = 0; k < 4; ++k) ++uses[edgeKey(q[k], q[(k + 1) % 4])];
        faces.push_back(q);
    }
    // The mesh.
    std::vector<int> vertexOf(nodes.size(), -1);
    std::set<int> usedLines;
    for (const auto& f : faces) {
        int vi[4];
        for (size_t k = 0; k < f.size(); ++k) {
            int& v = vertexOf[size_t(f[k])];
            if (v < 0) {
                v = r.mesh.m_V.Count();
                r.mesh.SetVertex(v, nodes[size_t(f[k])]);
            }
            vi[k] = v;
            const int a = f[k], b = f[(k + 1) % f.size()];
            for (int line : pieces[{std::min(a, b), std::max(a, b)}]) usedLines.insert(line);
        }
        if (f.size() == 3) {
            r.mesh.SetTriangle(r.mesh.m_F.Count(), vi[0], vi[1], vi[2]);
            ++r.triangles;
        } else {
            r.mesh.SetQuad(r.mesh.m_F.Count(), vi[0], vi[1], vi[2], vi[3]);
            ++r.quads;
        }
    }
    r.unused = int(n - usedLines.size());
    if (r.mesh.m_F.Count()) orient(r.mesh, up);
    return r;
}

PointsMesh meshFromPoints(const std::vector<ON_3dPoint>& points, const ON_Plane& plane, double maxEdge, double tolerance)
{
    PointsMesh r;
    std::vector<ON_2dPoint> flat;
    std::vector<ON_3dPoint> kept;
    // Points at one place seen from the plane: the first one counts.
    std::unordered_map<long long, std::vector<int>> grid;
    const double cell = std::max(tolerance * 4, 1e-12);
    auto key = [](long long x, long long y) { return x * 73856093LL ^ y * 19349663LL; };
    for (const ON_3dPoint& p : points) {
        const ON_2dPoint q = inPlane(plane, p);
        const long long gx = (long long)std::floor(q.x / cell), gy = (long long)std::floor(q.y / cell);
        bool dup = false;
        for (long long dx = -1; dx <= 1 && !dup; ++dx)
            for (long long dy = -1; dy <= 1 && !dup; ++dy) {
                const auto it = grid.find(key(gx + dx, gy + dy));
                if (it == grid.end()) continue;
                for (int k : it->second)
                    if (flat[size_t(k)].DistanceTo(q) <= tolerance) {
                        dup = true;
                        break;
                    }
            }
        if (dup) {
            ++r.duplicates;
            continue;
        }
        grid[key(gx, gy)].push_back(int(flat.size()));
        flat.push_back(q);
        kept.push_back(p);
    }
    const auto tris = delaunayTriangles(flat);
    std::vector<int> vertexOf(kept.size(), -1);
    for (const auto& t : tris) {
        // Triangles with no area (points in a row along the outline) are left out.
        const ON_2dPoint &a = flat[size_t(t[0])], &b = flat[size_t(t[1])], &c = flat[size_t(t[2])];
        const double cross = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        const double scale = std::max({a.DistanceTo(b), b.DistanceTo(c), c.DistanceTo(a)});
        if (!(std::abs(cross) > 1e-12 * scale * scale)) continue;
        if (maxEdge > 0) {
            const ON_3dPoint &pa = kept[size_t(t[0])], &pb = kept[size_t(t[1])], &pc = kept[size_t(t[2])];
            if (pa.DistanceTo(pb) > maxEdge || pb.DistanceTo(pc) > maxEdge || pc.DistanceTo(pa) > maxEdge) {
                ++r.tooLong;
                continue;
            }
        }
        int vi[3];
        for (int k = 0; k < 3; ++k) {
            int& v = vertexOf[size_t(t[size_t(k)])];
            if (v < 0) {
                v = r.mesh.m_V.Count();
                r.mesh.SetVertex(v, kept[size_t(t[size_t(k)])]);
            }
            vi[k] = v;
        }
        if (cross < 0) std::swap(vi[1], vi[2]);  // counterclockwise seen from the plane: facing its z axis
        r.mesh.SetTriangle(r.mesh.m_F.Count(), vi[0], vi[1], vi[2]);
    }
    if (r.mesh.m_F.Count()) freshNormals(r.mesh);
    return r;
}

}  // namespace dn
