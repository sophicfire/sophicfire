// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card UVMAT (docs/commands/uv_materials_export.md; roadmap 13 item 5, 14 item 3): texture coordinates for a mesh that
// has none, so a model taken to another program or engine carries its materials' images at their real size.
//
// The rule is the render window's (data/render_window/surface_uv.js, card THREE-TEX), here with Z up, so what is
// exported is what the render window shows: coordinates in metres;
//   floors, roofs and anything facing up or down (|normal.z| >= 0.7): u, v = x, y, the plan;
//   walls and other steep faces: unrolled along the surface. A triangle's u runs along the horizontal of its own plane
//   and v up its slope; from a first triangle the coordinates are carried across shared edges, so a curved wall gets
//   its length along the curve, vertical walls start at their real height and a straight wall's u is the distance
//   along it. Where the walk comes back round to itself (a closed cylinder) the vertex is doubled: the seam.
// No UV editing: nothing here is drawn or adjusted by hand.
//
// No Qt.
#pragma once

#include <vector>

#include "opennurbs.h"

namespace dn {

// `m` with texture coordinates (m_T, one a vertex). A mesh that has its own keeps them as they are (uvGenerated false).
// Else they are made by the rule above, in metres (`metresPerUnit`: the model's unit in metres): the faces stay as they
// are (a quad the seam runs through becomes two triangles), vertices are doubled only where two faces want different
// coordinates, normals are carried along.
// `source` (when given and coordinates were made): for each vertex of the result the vertex of `m` it is (a format that
// numbers coordinates apart from points, OBJ and USD, keeps `m`'s points welded with it); left empty when `m` is
// returned as it is.
ON_Mesh meshWithUv(const ON_Mesh& m, double metresPerUnit, std::vector<int>* source = nullptr);
// Whether a mesh's coordinates were made by meshWithUv (metres, to be placed by a tile size) or are its own.
bool uvGenerated(const ON_Mesh& m);

// How an image lies on the surface, as the render window's placeTexture: one image covers w x h metres, turned by
// `rotation` degrees, moved by (offX, offY) metres.
struct UvPlacement {
    double w = 1, h = 1, rotation = 0, offX = 0, offY = 0;
    bool identity() const { return w == 1 && h == 1 && rotation == 0 && offX == 0 && offY == 0; }
};
// Coordinates in metres -> coordinates in images (0..1 one image, origin at its lower left).
ON_2dPoint placeUv(const ON_2dPoint& metres, const UvPlacement& p);

}  // namespace dn
