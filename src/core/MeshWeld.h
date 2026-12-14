// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Weld, Unweld, UnifyMeshNormals, RebuildMeshNormals (docs/commands/mesh_weld.md). Only which faces share a vertex,
// the faces' direction and the normals change: the faces themselves and where their corners are stay.

#include "opennurbs.h"

namespace dn {

// Faces meeting at the same place (within `tolerance`) across an edge whose faces' normals differ by no more than
// `angleDegrees` share one vertex there (180: every vertex at one place becomes one). Vertex normals are worked out
// again, so welded places show smooth. Returns the number of vertices afterwards.
int weldMesh(ON_Mesh& mesh, double angleDegrees, double tolerance);

// Along edges whose two faces' normals differ by more than `angleDegrees` (0: every edge), each side gets its own
// vertices. With `modifyNormals` the vertex normals are worked out again (the split edges then show sharp); without,
// each new vertex keeps the normal it had. Returns the number of vertices afterwards.
int unweldMesh(ON_Mesh& mesh, double angleDegrees, bool modifyNormals);

// Turns faces so that faces next to each other (across an edge, matched by place) face the same way, starting in
// each connected piece from its first face; a closed piece is then turned outward as a whole. Returns how many faces
// were turned.
int unifyMeshNormals(ON_Mesh& mesh);

// Drops the stored face and vertex normals and works them out from the faces as they are.
void rebuildMeshNormals(ON_Mesh& mesh);

}  // namespace dn
