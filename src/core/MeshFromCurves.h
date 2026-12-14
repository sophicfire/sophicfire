// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Meshes from polylines, lines and points (docs/commands/mesh_from_curves_points.md): MeshPolyline, MeshFromLines,
// MeshFromPoints, AppendToMesh.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// MeshPolyline: each closed loop (its corners, without the closing point repeated) is filled with triangles; a loop
// lying inside another (near its plane) is a hole of it, a loop inside a hole is a new outline. Each outline with its
// holes gives one mesh, cut into triangles in the plane that fits the outline best, its corners kept where they are;
// it faces along `up` where it can. `skipped` gets how many loops could not be used (fewer than three corners, or no
// area seen from their plane).
std::vector<ON_Mesh> meshPolylines(const std::vector<std::vector<ON_3dPoint>>& loops, const ON_3dVector& up, double tolerance,
                                   int* skipped = nullptr);

// MeshFromLines: the lines are cut where they cross or touch each other; every triangle and quad the pieces close
// (with no line across it and no line's end inside it) becomes a face of one mesh. `unused` gets how many of the lines
// are on no face.
struct LinesMesh {
    ON_Mesh mesh;
    int triangles = 0, quads = 0, unused = 0;
};
LinesMesh meshFromLines(const std::vector<ON_Line>& lines, const ON_3dVector& up, double tolerance);

// MeshFromPoints: the points seen along the plane's z axis, joined into a Delaunay triangulation; each keeps its height.
// Points at one place (within `tolerance`, seen from the plane) are used once. With `maxEdge` > 0, triangles with a side
// longer than that are left out. The mesh faces along the plane's z axis.
struct PointsMesh {
    ON_Mesh mesh;
    int duplicates = 0, tooLong = 0;
};
PointsMesh meshFromPoints(const std::vector<ON_3dPoint>& points, const ON_Plane& plane, double maxEdge, double tolerance);

}  // namespace dn
