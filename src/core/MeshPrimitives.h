// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Mesh primitives (docs/commands/mesh_primitives.md): meshes made directly from a primitive's shape, with a chosen
// number of faces each way. Faces are quads, with triangles only at poles and points; vertices are shared along seams
// and at poles, so a closed shape gives one closed mesh, its faces turned outward.

#include <array>
#include <memory>

#include "core/PrimitiveShape.h"

namespace dn {

enum class MeshCapStyle { None, Triangles, Quads };

struct MeshFaceCounts {
    int x = 10, y = 10, z = 10;         // Box (Plane: x and y)
    int vertical = 10, around = 10;     // Sphere, Ellipsoid, Cylinder, Cone, TruncatedCone, Torus
    MeshCapStyle cap = MeshCapStyle::Quads;  // Cylinder, Cone, TruncatedCone
};

// Box: bottom four corners, then the four above them; nx along corner 0 to 1, ny along 0 to 3, nz upward.
std::unique_ptr<ON_Mesh> meshBox(const std::array<ON_3dPoint, 8>& corners, int nx, int ny, int nz);
// A flat grid over the four corners (in order round the rectangle), facing (c1 - c0) x (c3 - c0).
std::unique_ptr<ON_Mesh> meshPlane(const std::array<ON_3dPoint, 4>& corners, int nx, int ny);
// Half axes a, b, c along the frame's x, y, z; poles on its z axis. A sphere is a = b = c.
std::unique_ptr<ON_Mesh> meshEllipsoid(const ON_Plane& frame, double a, double b, double c, int vertical, int around);
// Cylinder, cone and truncated cone: from the bottom circle up `height` along its normal (negative: the other way),
// narrowing to `topRadius` (0: a point). Caps as `cap` (a point needs none).
std::unique_ptr<ON_Mesh> meshRound(const ON_Circle& bottom, double height, double topRadius, int vertical, int around,
                                   MeshCapStyle cap);
// The tube of radius `tube` going round `path`; `vertical` faces round the tube, `around` faces round the path.
std::unique_ptr<ON_Mesh> meshTorus(const ON_Circle& path, double tube, int vertical, int around);

// The mesh for a primitive's shape; null when the counts or the shape cannot give one.
std::unique_ptr<ON_Mesh> meshForShape(const PrimitiveShape& shape, const MeshFaceCounts& counts);

// The volume a closed mesh encloses, negative when its faces are turned inward.
double meshSignedVolume(const ON_Mesh& m);

// How many rings a quad cap has (the middle one of triangles): about as wide as the faces round its edge.
int capRings(int around);

}  // namespace dn
