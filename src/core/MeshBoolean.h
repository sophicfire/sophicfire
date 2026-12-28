// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MeshBooleanUnion, MeshBooleanDifference, MeshBooleanIntersection, MeshBooleanSplit (docs/commands/mesh_booleans.md).
//
// The two meshes' triangles are cut along the lines where they cross, the cut edges shared by both sides; each piece is
// kept or dropped by whether it lies inside or outside the other mesh, and what is kept is put together into one
// mesh. Where a triangle crosses another, which side of a plane or line a corner lies on is decided exactly (the signs
// of 3x3 and 2x2 determinants worked out without rounding when they are close to zero), and a crossing point is named
// by the corner, edge or triangle of each mesh it lies on, so the triangles on both sides of an edge get the same
// points and no cracks open. Triangles lying in one plane and overlapping are cut along each other's edges; the
// overlapping part is kept once (facing the same way) or dropped (facing each other) as the operation needs.

#include <functional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class MeshBoolOp { Union, Difference, Intersection };

struct MeshBooleanResult {
    std::vector<ON_Mesh> meshes;
    // The meshes cross or overlap somewhere (not merely touch at points).
    bool met = false;
    // Faces of the result whose pieces could not be cut into triangles (0 when all went well).
    int lostFaces = 0;
    int evenRegions = 0;  // card 58H: flat regions round the cut meshed again (evenFlatRegions)
    std::string error;
};

// Rings of naked edges (holes) a mesh has; 0 for a closed mesh.
int meshOpenings(const ON_Mesh& m);

// a ∪ b, a − b or a ∩ b of two closed meshes: one mesh (empty when nothing is left), closed, its normals outward, points
// at one place welded, sharp along the crossing and where the inputs were sharp.
// `evenFlat` false: the flat faces round the cut are left as the cut made them (card 58H's even meshing skipped): a
// preview redrawn on every move of the mouse (DrawCut's coarse cut) has no time for it and does not show the difference.
MeshBooleanResult meshBoolean(const ON_Mesh& a, const ON_Mesh& b, MeshBoolOp op, bool evenFlat = true);

// The sets: Union of all of `first` (the second set unused); Difference: each of `first` less every one of `second`
// (one mesh each); Intersection: the union of `first` with the union of `second`.
// `progress` (optional) is told how far the work is (0..1) after each pair is cut; when it answers false the work stops,
// nothing is made and `error` is "Cancelled.".
MeshBooleanResult meshBooleanSets(const std::vector<const ON_Mesh*>& first, const std::vector<const ON_Mesh*>& second,
                                  MeshBoolOp op, bool evenFlat = true, const std::function<bool(double)>& progress = {});

// `a` cut by the closed mesh `cutter`: its parts inside and outside, each connected piece a mesh of its own. A closed `a`
// gives closed pieces (a ∩ cutter and a − cutter); an open one gives its open pieces. `met` false: not cut.
MeshBooleanResult meshSplit(const ON_Mesh& a, const ON_Mesh& cutter);

// MeshSplit and MeshTrim (docs/commands/mesh_reduce_trim.md): `a` cut along the lines where `cutter` (open or closed)
// crosses it, each piece that hangs together across uncut edges a mesh of its own. `met` false: not cut.
MeshBooleanResult meshCut(const ON_Mesh& a, const ON_Mesh& cutter);

}  // namespace dn
