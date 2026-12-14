// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 44C (docs/commands/nodes_attributes.md, "测量场"): measures taken at every point or face of a geometry and written
// as attributes (card 43A) so Element Code, groups, loops and Copy to Points can act on them: the distance to another
// geometry (signed inside a closed one), the distance along the surface from sources (geodesic), the wall's thickness,
// the curvature (mean, Gaussian, the two principal), how many viewpoints see each element, how much it faces the sun, a
// point or a direction, and each element's own size (area, length).
//
// Our own code from public descriptions of the methods: a bounding volume tree over triangles for closest points and
// rays (Möller–Trumbore triangle test, Ericson's closest point on a triangle), fast marching on triangles with a
// virtual source in each triangle's plane (Kimmel & Sethian's idea), and discrete curvature by angle defect and the
// cotangent formula over mixed areas (Meyer, Desbrun, Schröder, Barr). Every element's value depends on itself only:
// the per-element work runs on all cores and gives the same numbers on one.

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/nodes/Attributes.h"
#include "opennurbs.h"

namespace dn::nodes::measure {

// Triangles with shared points (a geometry's faces, welded where points coincide).
struct TriMesh {
    std::vector<ON_3dPoint> v;
    std::vector<std::array<int, 3>> t;
    bool empty() const { return t.empty(); }
};

// The triangles of a mesh, SubD, surface, polysurface or extrusion (its display mesh for the smooth ones), points
// welded within a small tolerance (`vertexOf`, when given, gets the welded point of each mesh vertex for an ON_Mesh).
TriMesh trianglesOf(const attr::GeomPtr& g, std::vector<int>* vertexOf = nullptr);
// Several geometries' triangles together.
TriMesh trianglesOf(const std::vector<attr::GeomPtr>& gs);
// Every edge is shared by exactly two triangles.
bool isClosed(const TriMesh& m);

// A bounding volume tree over triangles: closest points and rays.
class RayTree {
public:
    explicit RayTree(TriMesh m);
    bool empty() const { return m_m.t.empty(); }
    const TriMesh& mesh() const { return m_m; }
    bool closed() const { return m_closed; }
    // The distance to the nearest point of the triangles (infinite when empty); that point, its triangle, and the
    // point's barycentric weights on it.
    double closest(const ON_3dPoint& p, ON_3dPoint* at = nullptr, int* tri = nullptr, double* bary = nullptr) const;
    // The first hit along o + s·d (d unit) for s in (tmin, tmax): s, or -1. `facing` 1: only triangles whose normal
    // points along d (the inside of a far wall); -1: only those facing back at the ray; 0: any.
    double hit(const ON_3dPoint& o, const ON_3dVector& d, double tmin, double tmax, int* tri = nullptr, int facing = 0) const;
    // Something is hit for s in (tmin, tmax).
    bool blocked(const ON_3dPoint& o, const ON_3dVector& d, double tmin, double tmax) const;
    // Inside the closed triangles (crossings along five fixed directions, the majority).
    bool inside(const ON_3dPoint& p) const;
    ON_3dVector triangleNormal(int tri) const;
    double diagonal() const { return m_diag; }

private:
    struct Node {
        ON_BoundingBox box;
        int left = -1, right = -1, first = 0, count = 0;
    };
    int build(int first, int count, int depth);
    TriMesh m_m;
    std::vector<int> m_order;
    std::vector<Node> m_nodes;
    std::vector<double> m_lo, m_hi, m_centre;  // while building: each triangle's box and centre (x y z each)
    bool m_closed = false;
    double m_diag = 0;
};

// Runs f(i) for i in [0, n) on all cores (`threads` 0) or on `threads`; stops early when `cancel` is set.
void parallelFor(size_t n, int threads, const std::atomic<bool>* cancel, const std::function<void(size_t)>& f);

struct Common {
    int threads = 0;  // 0: every core
    const std::atomic<bool>* cancel = nullptr;
};

// ---- the fields (each value per element of domain d of g; `error` when it cannot be measured)

// The distance from each element to the targets (meshes, surfaces, polysurfaces, SubDs, curves, points, point clouds),
// negative inside a closed target when `signedInside`; the nearest point in `closest`.
bool distanceTo(const attr::GeomPtr& g, attr::Domain d, const std::vector<attr::GeomPtr>& targets, bool signedInside, std::vector<double>& out,
                std::vector<ON_3dVector>* closest, std::string& error, const Common& c = {});

// The distance along the surface (geodesic, fast marching on its triangles) from the sources: points (each taken to
// the nearest point of the surface) and/or the elements flagged in `sourceFlags` (of domain d). Unreached: -1.
bool geodesicFrom(const attr::GeomPtr& g, attr::Domain d, const std::vector<ON_3dPoint>& sources, const std::vector<unsigned char>* sourceFlags,
                  std::vector<double>& out, std::string& error, const Common& c = {});

// The wall's thickness: from each element into the object along its normal to the far side (-1 where nothing is met;
// up to `maxDistance` when above 0).
bool thickness(const attr::GeomPtr& g, attr::Domain d, double maxDistance, std::vector<double>& out, std::string& error, const Common& c = {});

// Mean, Gaussian and the two principal curvatures (max >= min) at each element; positive mean on a sphere whose normals
// point out. Surfaces and polysurfaces: exact, from the surface at the element; meshes and SubDs: discrete.
struct Curvature {
    std::vector<double> mean, gauss, kmax, kmin;
};
bool curvature(const attr::GeomPtr& g, attr::Domain d, Curvature& out, std::string& error, const Common& c = {});

// How many of the viewpoints each element sees (the segment between them meets no obstacle and, with `facingOnly`,
// the element faces the viewpoint); the share of the viewpoints in `fraction`. The geometry blocks itself when
// `selfBlocks`. Viewpoints farther than `maxDistance` (above 0) are not seen.
bool visibility(const attr::GeomPtr& g, attr::Domain d, const std::vector<ON_3dPoint>& viewpoints, const std::vector<attr::GeomPtr>& obstacles,
                bool selfBlocks, bool facingOnly, double maxDistance, std::vector<long long>& count, std::vector<double>& fraction, std::string& error,
                const Common& c = {});

// How much each element faces a way: the cosine between its normal and the way (1 straight at it, 0 side on, -1 away);
// the way is `direction`, or towards `target` from each element when `towardsPoint`.
bool facing(const attr::GeomPtr& g, attr::Domain d, const ON_3dVector& direction, const ON_3dPoint& target, bool towardsPoint, std::vector<double>& out,
            std::string& error, const Common& c = {});

// Each element's own size: a face's area, an edge's length, a point's share of the area round it (each
// face round it, shared equally by its corners), a corner's of its face, the whole's area (or a curve's length).
bool sizes(const attr::GeomPtr& g, attr::Domain d, std::vector<double>& out, std::string& error);

// Where the elements are and which way they face, as the fields use them (the display mesh's normal where a
// geometry has none at an element).
void elementFrames(const attr::GeomPtr& g, attr::Domain d, std::vector<ON_3dPoint>& pos, std::vector<ON_3dVector>& nrm, const RayTree* own = nullptr);

}  // namespace dn::nodes::measure
