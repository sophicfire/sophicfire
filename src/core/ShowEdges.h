// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ShowEdges (docs/commands/show_edges.md): the naked edges (on one face only), the non-manifold ones (on three or
// more) and the rest of surfaces, polysurfaces and meshes.

#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn {

// Connected naked (or non-manifold) edges: one opening's outline, one seam left unjoined.
struct EdgeGroup {
    std::vector<std::shared_ptr<const ON_Curve>> curves;
    double length = 0;
    ON_BoundingBox box;
};

struct EdgeReport {
    std::vector<std::shared_ptr<const ON_Curve>> naked, nonManifold, other;
    std::vector<ON_3dPoint> nakedEnds;  // each naked edge's two ends (a tiny gap shows as two dots)
    std::vector<EdgeGroup> nakedGroups, nonManifoldGroups;  // longest first
    double nakedLength = 0;
    int objectsWithNaked = 0;
};

EdgeReport findEdges(const std::vector<const ON_Geometry*>& objects, double tol);

// ShowEnds (docs/commands/analyze_small_tools.md): the ends of open curves, and the pairs of ends that nearly meet but
// do not (farther apart than `tol`, nearer than `nearLimit`: each end with its nearest other end).
struct CurveEndReport {
    std::vector<ON_3dPoint> ends;
    struct Gap {
        ON_3dPoint a, b;
        double distance = 0;
    };
    std::vector<Gap> gaps;  // nearest first
};
CurveEndReport findCurveEnds(const std::vector<const ON_Curve*>& curves, double tol, double nearLimit);

}  // namespace dn
