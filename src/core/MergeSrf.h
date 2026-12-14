// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MergeSrf (docs/commands/merge_srf.md): two untrimmed surfaces that share a whole edge, made into one surface.

#include <memory>
#include <string>

#include <opennurbs.h>

namespace dn {

// How far apart two edges lie at most (each sampled, measured to the other).
double edgeGap(const ON_BrepEdge& a, const ON_BrepEdge& b);

// Why this edge cannot be merged ("" if it can): a polysurface, a trimmed surface, a seam.
std::string mergeEdgeRefusal(const ON_Brep& b, int edge);

struct MergeResult {
    std::unique_ptr<ON_Brep> brep;
    double deviation = 0;  // how far the shape moved (Smooth, or edges running on different parameters)
    std::string note;      // something the user should know, e.g. a crease kept
    std::string why;       // when there is no result
};

// The surface of `a` and the surface of `b` joined across edge `ea` of `a` and `eb` of `b`; the normal follows `a`.
// With `smooth` the seam is made tangent continuous where it can be (only the points near it move).
MergeResult mergeSurfaces(const ON_Brep& a, int ea, const ON_Brep& b, int eb, bool smooth, double tol);

}  // namespace dn
