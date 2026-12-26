// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Cutting a brep's faces along curves that lie on them (step two of docs/commands/boolean.md): each
// face becomes the pieces the curves divide it into, each piece a face of its own on the same surface
// with the curves as new trims; the pieces stay joined along the curves.

#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn {

// A curve on face `face`: in space and in the face's (u, v); the two agree within tol. It may run
// from boundary to boundary, end where another curve on the face ends, or be a closed loop.
struct FaceCurve {
    int face = -1;
    const ON_Curve* uv = nullptr;
    const ON_Curve* curve = nullptr;
};

struct SplitResult {
    std::unique_ptr<ON_Brep> brep;  // null if it could not be built
    std::vector<int> fromFace;      // for each face of `brep`, the face of the input it is part of
    // Batch 34B: walks round a face's pieces that did not close (a cut ending inside the face): 0 when every loop closed.
    int openWalks = 0;
};

// Curves running along a face's own boundary are ignored (they would not divide it).
// `edgePoints`: further points where edges are to be split (edge index, point on it), e.g. for Join
// where another surface's edge ends partway along one.
// Curves on one face that cross one another, or of which one ends on another, are broken where they meet.
// `breakAtBorder`: a curve that touches or crosses its face's boundary on its way is broken there too, where it meets
// one loop of the boundary in two places or more (a circle touching the four sides of a square: the four corners are
// four pieces). For curves a user gives; not for cuts whose edges must match another solid's edge for edge (a Boolean:
// the other solid's face has that curve unbroken).
SplitResult splitFaces(const ON_Brep& b, const std::vector<FaceCurve>& curves, double tol,
                       const std::vector<std::pair<int, ON_3dPoint>>& edgePoints = {}, bool breakAtBorder = false);

}  // namespace dn
