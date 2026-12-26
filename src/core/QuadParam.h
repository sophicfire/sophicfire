// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A seamless grid parametrization of a cross field on a triangle mesh (QuadRemesh's global layout,
// docs/commands/remesh_retopo.md, 修正 2026-11-18: the user found the structure lines not beautiful enough).
//
// How (our own code, after the published idea of "mixed-integer quadrangulation" / integer-grid maps): every triangle
// gets a frame of the cross; the frames are turned to agree across a spanning tree of the triangles, and the edges the
// tree does not cross (pruned to what joins the cross field's turning points, the open edges and the handles) are cut
// open. Each point gets a (u, v) per piece of its fan between cuts; across a cut the two sides differ by a quarter turn
// and a step, the same along each run of the cut. (u, v) is found by least squares over the whole surface (its slope
// following the cross at the grid step wanted), then the steps across the cuts, the turning points, the sharp corners
// and the lines that should run along grid lines are rounded to whole numbers a few at a time, solving again after
// each round. The quads are where whole-number lines of u and v cross; the points of the triangle mesh on one crossing
// share it.

#include <array>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SeamlessParamInput {
    std::vector<ON_3dPoint> V;
    std::vector<std::array<int, 3>> F;    // turning the same way
    std::vector<ON_3dVector> dir;         // per triangle: one arm of the cross (laid into its plane)
    std::vector<char> dirFixed;           // per triangle: the arm stays (along a hard or open edge); may be empty
    std::vector<double> step;             // per triangle: the grid step wanted
    std::vector<std::pair<int, int>> isoEdges;  // edges that should lie along a grid line (hard, open, guides)
    std::vector<char> gridPoint;          // per point: on a grid crossing (sharp corners); may be empty
    int fieldSweeps = 0;                  // smoothing of the triangles' crosses before (the fixed ones stay)
    std::function<bool()> go;             // false: stop
    // What the direct solver's factor may take, in bytes (SparseSchur.h); a system that needs more is solved by
    // iteration as before 2026-12-24, which is several times slower. 0: 512 MB.
    size_t directBytes = 0;
};

struct SeamlessParam {
    bool ok = false;
    std::string why;
    std::vector<std::array<double, 2>> uv;  // per triangle corner (3 * triangle + corner)
    int singularities = 0, cutEdges = 0, chains = 0, integers = 0, flipped = 0;
    // How far the grid is from what was asked: the triangles' stretch (|slope * step - 1| over both directions, mean by
    // area), and how far the lines meant to run along grid lines are off them (mean, in steps).
    double stretch = 0, isoOff = 0;
};

SeamlessParam seamlessParam(const SeamlessParamInput& in);

// Card 39W1: called on this thread when seamlessParam has set up its system (most of a QuadRemesh pass's memory is
// taken by then); QuadRemesh's two layouts use it to tell whether the second fits beside the first. Empty: none.
void setSeamlessSystemHook(std::function<void()> hook);

}  // namespace dn
