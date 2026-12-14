// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Voxel fields shared by ShrinkWrap (docs/commands/remesh_ngons.md), VoxelRemesh (docs/commands/remesh_retopo.md) and the
// voxel objects (docs/commands/voxel.md): a regular grid of values, the exact distance transform, a triangle tree
// (closest points, rays, winding numbers), a solid's signed distance on a grid, and the surface where a field crosses a
// level. Our own code after published ideas (Felzenszwalb-Huttenlocher distance transform, Barill et al. fast winding
// numbers, marching tetrahedra).
//
// The interface is kept stable for the sessions building on it: add to it, do not change what is here.

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

#include "opennurbs.h"
#include "core/PointsFromObjects.h"  // closestOnTriangle

namespace dn {

// ---------------------------------------------------------------- a grid of values

// nx x ny x nz values at points origin + (i, j, k) * h, x fastest.
struct ScalarGrid {
    ON_3dPoint origin = ON_3dPoint::Origin;
    double h = 1;
    size_t nx = 0, ny = 0, nz = 0;
    std::vector<float> v;

    size_t count() const { return nx * ny * nz; }
    size_t at(size_t i, size_t j, size_t k) const { return (k * ny + j) * nx + i; }
    ON_3dPoint node(size_t i, size_t j, size_t k) const
    {
        return origin + ON_3dVector(double(i) * h, double(j) * h, double(k) * h);
    }
    ON_3dPoint node(size_t id) const { return node(id % nx, (id / nx) % ny, id / (nx * ny)); }
    // A grid over `box` grown by `pad` on every side, `h` apart (values 0).
    static ScalarGrid over(const ON_BoundingBox& box, double h, double pad);
    // The value at a point, trilinear between the nodes (clamped to the grid).
    double sample(const ON_3dPoint& p) const;
    // Its gradient there (central differences of `sample`).
    ON_3dVector gradient(const ON_3dPoint& p) const;
};

// The grid step that keeps a box of this size to about `cells` cells along its longest side.
double gridStepFor(const ON_BoundingBox& box, int cells);

// Squared distances (in grid steps) from every node to the nearest node of a set, in place: `f` is 0 on the set and
// FLT_MAX elsewhere (exact Euclidean distance transform, separable in x, y, z).
void squaredDistanceTransform(std::vector<float>& f, size_t nx, size_t ny, size_t nz);

// closestOnTriangle(p, a, b, c): the point of triangle abc nearest p (core/PointsFromObjects.h, included above).

// ---------------------------------------------------------------- triangles in a tree

using Triangle3 = std::array<ON_3dPoint, 3>;

// The triangles of these meshes (quads cut in two).
std::vector<Triangle3> trianglesOfMeshes(const std::vector<const ON_Mesh*>& meshes);

// A bounding-volume tree over triangles: the nearest point, the first hit along a ray, and the winding number (how many
// times the triangles wind round a point: about 1 inside a closed surface turning outwards, 0 outside; between for open
// or holed surfaces, so "inside" is winding > 0.5 and holes are bridged sensibly).
class TriangleTree {
public:
    TriangleTree() = default;
    explicit TriangleTree(std::vector<Triangle3> tris);
    bool empty() const { return m_tris.empty(); }
    const std::vector<Triangle3>& triangles() const { return m_tris; }
    ON_BoundingBox box() const;

    struct Nearest {
        ON_3dPoint point = ON_3dPoint::UnsetPoint;
        double distance = 1e300;
        int triangle = -1;
    };
    // The nearest point of the triangles (none further than maxDistance).
    Nearest nearest(const ON_3dPoint& p, double maxDistance = 1e300) const;
    // The first hit along the ray from `from` along `dir` (both ways when `bothWays`), at ray parameter t (|dir| units);
    // false when there is none.
    bool ray(const ON_3dPoint& from, const ON_3dVector& dir, double& t, int* triangle = nullptr, bool bothWays = false) const;
    // The hit along the whole line through `from` along `dir` that comes first going along `dir` (the smallest t, negative
    // ones too): what a viewer looking along `dir` sees, whatever side of the object `from` lies (an orthographic view's
    // mouse ray starts on its view plane, maybe inside the object).
    bool firstAlongLine(const ON_3dPoint& from, const ON_3dVector& dir, double& t, int* triangle = nullptr) const;
    // The winding number at p (accurate near the triangles, a far cluster's pull taken as one dipole; `beta` how far a
    // cluster must be, in its own sizes, to be taken so).
    double winding(const ON_3dPoint& p, double beta = 2.0) const;
    // The triangle's unit normal.
    ON_3dVector normal(int triangle) const;

private:
    struct Node {
        ON_BoundingBox box;
        int left = -1, right = -1;  // children (-1: a leaf)
        int first = 0, count = 0;   // leaf: triangles m_order[first .. first + count)
        ON_3dPoint centre;          // area-weighted centre of its triangles
        ON_3dVector areaNormal;     // sum of area * normal (half the cross products)
        double radius = 0;          // from centre to the box's furthest corner
    };
    int build(int first, int count);
    std::vector<Triangle3> m_tris;
    std::vector<int> m_order;
    std::vector<Node> m_nodes;
};

// ---------------------------------------------------------------- a solid's signed distance

struct SolidFieldSettings {
    double h = 0;        // grid step (0: from `cells`)
    int cells = 128;     // cells along the box's longest side when h is 0
    double pad = 0;      // extra room round the box (0: three steps)
    int threads = 0;     // 0: as many as the machine has
};

// The signed distance (model units) from every node to the triangles' surface: positive inside (winding > 0.5),
// negative outside. Exact within about two steps of the surface, the distance transform's further out. Empty grid
// (count() 0) when cancelled or there is nothing; `progress` (0..1) gives false to stop.
ScalarGrid solidSignedDistance(const TriangleTree& tree, const SolidFieldSettings& s,
                               const std::function<bool(double)>& progress = {});

// Inside or not at every node of `grid` (its values untouched): 1 where the winding number is above 0.5. The same test
// solidSignedDistance makes, for voxelising a solid into cells (cell centres are nodes of a grid moved half a step).
std::vector<char> solidInside(const TriangleTree& tree, const ScalarGrid& grid, int threads = 0,
                              const std::function<bool(double)>& progress = {});

// ---------------------------------------------------------------- the surface where a field crosses a level

// The closed triangle mesh where the grid's values cross `level` (each cube cut into six tetrahedra the same way in
// every cube, so neighbouring cubes agree and the surface closes up), facing from the values above the level to those
// below (from inside to outside when inside is positive). Points shared by neighbouring triangles; no normals.
ON_Mesh isoSurface(const ScalarGrid& g, double level = 0, const std::function<bool(double)>& progress = {});

// Taubin smoothing (shrink-free): `passes` rounds of a +0.5 and a -0.53 step towards the neighbours' mean.
void taubinSmooth(ON_Mesh& m, int passes);

}  // namespace dn
