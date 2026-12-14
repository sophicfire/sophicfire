// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Inset (docs/commands/inset.md): planar faces each given a band round their edge, `distance` wide, by lines drawn
// on them (the solid's shape does not change).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct InsetResult {
    std::unique_ptr<ON_Brep> brep;  // null when refused (why says so)
    std::string why;
};

// The lines each face would get (the inner outlines, and the corner lines with `cornerLines`), for previews.
std::vector<std::unique_ptr<ON_Curve>> insetLines(const ON_Brep& b, const std::vector<int>& faces, double distance,
                                                  bool cornerLines, double tol, std::string& why);

// The faces split along those lines.
InsetResult insetFaces(const ON_Brep& b, const std::vector<int>& faces, double distance, bool cornerLines, double tol);

// How far a point lies from a face's outer edge (in the face's plane); negative when it is off the face's plane box.
double distanceToFaceEdge(const ON_Brep& b, int face, const ON_3dPoint& p);

}  // namespace dn
