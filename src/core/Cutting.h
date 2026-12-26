// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Cutting curves and surfaces with curves, surfaces and points: the part Split and Trim share
// (docs/commands/split_trim_surfaces.md).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/SurfaceIntersect.h"

namespace dn {

// Positions along `c` (segment units, as cutPositions gives them) where cutters cut it: curves where
// they cross it, surfaces and polysurfaces where it passes through them, point objects lying on it
// (within tol). Sorted, without duplicates.
std::vector<double> curveCutPositions(const ON_Curve& c, const std::vector<const ON_Geometry*>& cutters, double tol);

// A surface or polysurface cut into regions by cutters: surfaces and polysurfaces along where they meet
// it; curves swept along `dir` into a blade (a curve lying in a flat face seen edge-on along `dir` is
// swept along that face's normal instead). Point objects do not cut surfaces.
struct BrepPieces {
    std::unique_ptr<ON_Brep> whole;  // the input with its faces cut; pieces still joined along the cuts
    std::vector<int> fromFace;       // per face of `whole`: the input face it is part of
    std::vector<int> region;         // per face of `whole`: which region (0 .. regions-1)
    int regions = 0;                 // 1 when the cuts divide nothing
    bool cut = false;                // whether any cutter met it at all
    std::string warning;
};
BrepPieces cutBrep(const ON_Brep& target, const std::vector<const ON_Geometry*>& cutters, const ON_3dVector& dir, double tol);

// The same, with the cuts given: each lies on face `faceA` of `target`, with its curve in space (`curve`)
// and in that face's (u, v) (`uvA`). Other members of FaceCut are not used.
// Cuts that cross one another are broken where they meet. `breakAtBorder` (cutBrep sets it): a cut that touches or
// crosses the boundary on its way is broken there too (core/SplitBrep.h: splitFaces).
BrepPieces splitAlong(const ON_Brep& target, const std::vector<FaceCut>& cuts, double tol, bool breakAtBorder = false);

// The faces of one region, joined as they are in `whole`.
std::unique_ptr<ON_Brep> regionBrep(const BrepPieces& p, int region);
// Everything but one region, as its connected pieces (first the largest).
std::vector<std::unique_ptr<ON_Brep>> withoutRegion(const BrepPieces& p, int region);
// The region whose piece lies nearest `at`, preferring pieces of input face `face` when as near (-1 if none).
int regionAt(const BrepPieces& p, int face, const ON_3dPoint& at);

}  // namespace dn
