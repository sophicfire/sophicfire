// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Bounce (docs/commands/analysis_annotation.md): a ray reflected off surfaces, polysurfaces and meshes. Each hit is found
// on a fine mesh first, then made exact on the face's own surface (Newton's method on S(u,v) = start + t * direction);
// a mesh object's hits are on its triangles.

#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn {

// The things a ray can hit, meshed once (a Bounce command keeps one while the direction is chosen).
class BounceTargets {
public:
    // Surfaces, polysurfaces and meshes; anything else is passed over.
    void add(const ON_Geometry& g);
    bool empty() const { return m_items.empty(); }
    ON_BoundingBox box() const { return m_box; }
    // The nearest hit along the ray beyond `minT`: the distance, the point and the surface's normal there (unit).
    bool hit(const ON_3dPoint& from, const ON_3dVector& dir, double minT, double& t, ON_3dPoint& at, ON_3dVector& normal) const;

private:
    struct Item {
        ON_Mesh mesh;
        std::shared_ptr<const ON_Brep> brep;  // null for a mesh object
        std::vector<int> face;                // per mesh vertex: the brep face it lies on
        std::vector<ON_2dPoint> uv;           // and its parameters there
    };
    std::vector<Item> m_items;
    ON_BoundingBox m_box;
};

struct BounceResult {
    std::vector<ON_3dPoint> path;  // the start, each hit, and the end of the last leg
    int hits = 0;
    double length = 0;
};

// The ray from `start` along `dir`, reflected at most `maxBounces` times; the leg after the last hit (or the ray when
// nothing is hit) is `tail` long.
BounceResult bounce(const BounceTargets& targets, const ON_3dPoint& start, ON_3dVector dir, int maxBounces, double tail);

}  // namespace dn
