// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FilletEdge (docs/commands/fillet_edge.md, fillet_corners.md): edges of a polysurface rounded with a ball
// of one radius rolled along them; where chosen edges meet at a vertex they are done together.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct FilletResult {
    std::unique_ptr<ON_Brep> brep;  // the polysurface with the edges rounded (null if none could be)
    std::vector<int> failed;        // input edges that could not be rounded
    std::vector<std::string> why;   // for each failed edge, why
    std::vector<std::string> notes; // things worth saying about edges that were done
};

// Rounds each of `edges` (indices into b.m_E; each between two faces)
// with radius `radius`: the faces either side are cut back where the ball touches them, the faces at the
// edge's ends are cut to the fillet's outline, and a fillet surface joins them. Edges are done one after
// another; those that fail are left as they are.
FilletResult filletEdges(const ON_Brep& b, const std::vector<int>& edges, double radius, double tol);

// Chosen edges meeting at corners that cannot be done yet (docs/commands/fillet_corners.md: more than
// three at a vertex, outer and inner edges together, ...), and why; empty if none.
std::vector<int> cornersNotDone(const ON_Brep& b, const std::vector<int>& edges, bool chamfer, std::string& why);

// ChamferEdge (docs/commands/chamfer.md): the same, with a flat (ruled) face instead of the round one, cut
// `distance` from the edge on both faces (measured with the faces' angle at the edge's middle; where it
// changes along the edge, a note says how wide the chamfer gets).
FilletResult chamferEdges(const ON_Brep& b, const std::vector<int>& edges, double distance, double tol);

// BlendEdge (docs/commands/blend_edge.md): the same width as ChamferEdge's `distance`, with a smooth quintic section that
// leaves a flat face without curvature (no visible seam). Edges meeting at a corner are done where two meet at an angle
// with a third edge left sharp (a ring round a face: the blends cut each other there) or run on smoothly; three blended
// edges meeting at one corner get a corner patch meeting the three blends with the same curvature (card 39C1).
FilletResult blendEdges(const ON_Brep& b, const std::vector<int>& edges, double distance, double tol);

// FilletSrf (docs/commands/fillet_srf.md): a fillet between two single surfaces. `pickA`, `pickB` are
// points on the halves to keep: the ball sits in the corner between them. With `extend`, untrimmed
// surfaces are widened towards the fillet when they stop short of it; with `trim`, both are cut where the
// ball touches them and the picked pieces kept (else they are returned unchanged).
struct FilletSrfResult {
    std::unique_ptr<ON_Brep> fillet, first, second;  // null fillet: failed (see why)
    std::string why;
};
FilletSrfResult filletSurfaces(const ON_Brep& a, const ON_3dPoint& pickA, const ON_Brep& b, const ON_3dPoint& pickB,
                               double radius, bool extend, bool trim, double tol);

// ChamferSrf: the same with a straight (ruled) chamfer, `distance` from where the surfaces meet on both.
FilletSrfResult chamferSurfaces(const ON_Brep& a, const ON_3dPoint& pickA, const ON_Brep& b, const ON_3dPoint& pickB,
                                double distance, bool extend, bool trim, double tol);

}  // namespace dn
