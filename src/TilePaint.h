// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Pictures of tile units (card TILE-LIB; docs/commands/subd_nodes_tiles.md): a unit tiled on a flat 3 x 3 patch (or on
// a round cage), welded and smoothed as TileFaces does it, drawn shaded with our own painter. Qt Gui only: the picker
// and tools/tile_previews (the contact sheet and the checks) both use it.

#include <QImage>
#include <string>

class ON_Mesh;

namespace dn {

struct TileCage;
struct TileOptions;

// A mesh drawn shaded from above at an angle (back to front, a z-buffer per pixel), fitted into w x h.
QImage tilePaintMesh(const ON_Mesh& m, int w, int h);
// A flat n x n cage of unit squares (z = 0, normals up).
TileCage tileFlatCage(int n);
// A round cage: an icosahedron's triangles each split into three quads (points where three, four and five faces meet),
// `splits` more times into quads, on a sphere of radius r.
TileCage tileRoundCage(double r, int splits);
// The options the pictures use for a unit (its alternation or random turns, smoothing `level`).
TileOptions tilePreviewOptions(const std::string& unitName, int level, double thickness);
// The unit `name` tiled on a 3 x 3 patch (5 x 5 for one turned at random), drawn size x size (empty when there is no such unit).
QImage tilePatchPicture(const std::string& name, int size);

}  // namespace dn
