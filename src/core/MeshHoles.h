// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FillMeshHole, FillMeshHoles, DupMeshHoleBoundary (docs/commands/mesh_holes.md). A hole is a closed ring of naked
// edges (edges only one face uses, matched by where their ends are). Holes are filled flat: the ring is cut into
// triangles (ear clipping on the plane that fits it best) without new points inside.

#include <vector>

#include "opennurbs.h"

namespace dn {

struct MeshHole {
    // Round the ring in the direction a face filling it goes (so the fill faces the same way as the faces round it):
    // the mesh vertex at each corner (taken from the face along the edge leaving it) and its place.
    std::vector<int> vertices;
    std::vector<ON_3dPoint> points;
    std::vector<int> faces;     // the face along the edge leaving each corner
    std::vector<int> arriving;  // the vertex the face along the edge arriving at each corner uses there
    double length = 0;  // round the ring
    double area = 0;    // of the flat patch filling it (half the length of its Newell vector)
};

// Every ring of naked edges. Naked edges that do not close into a ring (faces turned against each other) are left out.
std::vector<MeshHole> meshHoles(const ON_Mesh& mesh);

// Which hole is the open mesh's outer boundary rather than a hole: the one with the largest patch, when that patch is
// at least `outerShare` of the mesh's own area (a nearly closed mesh has none). -1 when there is none.
int outerBoundary(const ON_Mesh& mesh, const std::vector<MeshHole>& holes, double outerShare = 0.3);

// Cuts the hole into triangles and adds them. Where a fill face meets the faces round the hole at no more than 60
// degrees it shares their vertex (the join shows smooth); at a sharper join it gets its own (the join shows sharp).
// Normals are worked out again. Returns the faces added, 0 when the ring cannot be cut (it crosses itself on its
// plane) and the mesh is left as it was.
int fillMeshHole(ON_Mesh& mesh, const MeshHole& hole);

struct FillHolesResult {
    int filled = 0;   // holes filled
    int faces = 0;    // faces added
    int skipped = 0;  // holes that could not be cut
    int left = 0;     // rings still open afterwards (the outer boundary when it is kept, and the skipped holes)
    int flipped = 0;  // meshes closed up inside out, turned to face out (card 58H, the command's count)
};
// Fills every hole; the outer boundary (outerBoundary) too only with `fillOuter`.
FillHolesResult fillMeshHoles(ON_Mesh& mesh, bool fillOuter);

// The hole whose ring passes within `tolerance` of `point`, nearest first; -1 when none does.
int holeNear(const std::vector<MeshHole>& holes, const ON_3dPoint& point, double tolerance);

// The hole's ring as a closed polyline.
ON_PolylineCurve holeCurve(const MeshHole& hole);

}  // namespace dn
