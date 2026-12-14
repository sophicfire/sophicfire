// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Panelization of curved surfaces into flat quad panels (SketchFromPolysurface; the user, 2026-11-15: real flat quad panels).
#pragma once

#include <vector>

#include "opennurbs.h"

namespace dn {

// Panels as polygons on shared points.
struct PanelMesh {
    std::vector<ON_3dPoint> points;
    std::vector<std::vector<int>> faces;  // each counter-clockwise seen from outside (the surface's normal side)
};

// Quads made flat (to within `tol`) by the smallest move: every point moved only along its surface normal (two ways on a
// crease), the least total move that makes every quad flat (minimum-norm Gauss-Newton). Returns the largest move.
double planarizePanels(PanelMesh& mesh, double tol);

}  // namespace dn
