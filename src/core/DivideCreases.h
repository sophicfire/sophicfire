// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// DivideAlongCreases (docs/commands/divide_along_creases.md): a surface's faces divided where they fold (along a
// parameter line, the tangent planes on its two sides differ), and with `atTangents` also where they bend on a sudden
// (tangent on both sides, the bending different), still joined.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/SplitIso.h"

namespace dn {

// Where a face folds (and, with atTangents, where its bending jumps): the parameter lines through it. `smooth` gets how
// many lines bend on a sudden that were not taken (atTangents off).
std::vector<IsoLine> creasesOf(const ON_BrepFace& f, bool atTangents, double angleTol, int* smooth = nullptr);

struct CreaseResult {
    std::unique_ptr<ON_Brep> brep;  // the brep with its faces divided (null when nothing was divided)
    int creases = 0;                // lines divided along
    int smooth = 0;                 // sudden bends left (atTangents off)
    std::string why;
};
CreaseResult divideAlongCreases(const ON_Brep& b, bool atTangents, double angleTol, double tol);

}  // namespace dn
