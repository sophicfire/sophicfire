// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The teeth of the curvature graph (docs/commands/curvature_graph.md).

#include <memory>
#include <vector>

#include <opennurbs.h>

namespace dn {

// One unbroken comb along a curve or a line on a surface. The tooth at at[i] ends at at[i] + scale * tooth[i]. At a knot
// there are two samples at one place, so a jump in curvature stays a jump. The line through the tips has its own samples
// (lineAt, lineTooth), closer together where the curvature changes fast: it has to look like a curve however few teeth
// there are.
struct CombRun {
    std::vector<ON_3dPoint> at;
    std::vector<ON_3dVector> tooth;
    std::vector<ON_3dPoint> lineAt;
    std::vector<ON_3dVector> lineTooth;
};

struct CombOptions {
    int density = 2;   // 1 to 10
    int surface = 0;   // lines on surfaces: 0 both directions, 1 running along U, 2 running along V
    bool operator==(const CombOptions& o) const { return density == o.density && surface == o.surface; }
};

struct CombSet {
    std::vector<CombRun> runs;
    int lines = 0;      // lines on surfaces there were to draw
    int linesShown = 0; // and how many were kept
};

constexpr int kMaxCombLinesPerObject = 40;

// Curves and polysurfaces; anything else gives an empty set.
CombSet curvatureCombs(const ON_Geometry& g, const CombOptions& options);
std::shared_ptr<const CombSet> cachedCombs(const std::shared_ptr<const ON_Geometry>& g, const CombOptions& options);

// The factor that makes the tall teeth about 10% of the size of a typical object among these (their median), leaving out
// the few tallest (a near-corner would otherwise shrink everything else out of sight). 0 if nothing here is curved.
double autoCombFactor(const std::vector<std::shared_ptr<const ON_Geometry>>& objects, const CombOptions& options);

}  // namespace dn
