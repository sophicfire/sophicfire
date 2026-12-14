// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SubDRelax and the better Stitch (docs/commands/subd_stitch_relax.md), on a SubD's control net (core/SubDNet.h).
//
// Relax pulls points toward the middle of their neighbours: every round works from where the points were after the
// round before (so the order they are visited in does not matter), points further out from the picked ones are pulled
// less, points on open edges can be kept still, and the pull can be kept along the surface (its part along the point's
// normal taken off) so the shape does not shrink.
//
// Stitch takes two runs of edges (or two points) and welds them point to point. A run that is not open first has the
// face on the side facing the other run taken off along each of its edges, so the weld leaves no edge with three faces.
// After the weld the points round the seam are relaxed so it runs smoothly.

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/SubDNet.h"

namespace dn {

struct RelaxOptions {
    double strength = 0.25;  // 0 .. 1: how far toward the neighbours' middle per round
    int iterations = 4;      // rounds
    int rings = 1;           // rings of neighbours round the picked points relaxed too (weaker further out)
    bool preserveBoundary = true;  // points on open edges stay where they are
    bool tangential = true;        // the pull along the point's normal is taken off
};

// The points within `rings` edge steps of `seeds`, with their step count (seeds 0).
std::map<int, int> ringDistances(const SubDNet& net, const std::vector<int>& seeds, int rings);
// Relaxes `seeds` and their rings; gives how many point moves were made (summed over the rounds).
int relaxNet(SubDNet& net, const std::vector<int>& seeds, const RelaxOptions& options);

// Edges put in runs (any edges, open or not): each run its points in order along it, closed when it comes round. Empty
// with `why` when the edges branch.
std::vector<EdgeChain> edgeRuns(const SubDNet& net, const std::vector<std::pair<int, int>>& edges, std::string* why = nullptr);
// For each edge of `run` with two faces: the face to take off so the run opens toward `toward` (its middle near
// `toward`, its normal pointing at it, its middle near the edge's).
std::vector<int> facesFacing(const SubDNet& net, const EdgeChain& run, const ON_3dPoint& toward);
// Run b's points in the order that matches run a's (forward or back, and for closed runs every start), by the sum of
// squared distances with a term for the edges' directions and lengths. Empty when they do not match (closed against
// open, or a different number of points).
std::vector<int> alignRuns(const SubDNet& net, const EdgeChain& a, const EdgeChain& b);
// Each pair's points welded to their middle (pairs sharing a point all go to one), faces left with fewer than three
// corners dropped, points unused dropped; then the seam relaxed (`iterations` rounds of `strength`, `rings` rings). Gives
// the old -> new point numbers.
std::vector<int> weldPairs(SubDNet& net, const std::vector<std::pair<int, int>>& pairs, int iterations, double strength, int rings);

// Stitch on one net (the two objects already in it): `edges` (two runs) or `points` (two points). Gives what it did in
// `said`; false with `why`.
bool stitchNet(SubDNet& net, const std::vector<std::pair<int, int>>& edges, const std::vector<int>& points, std::string& said,
               std::string* why = nullptr);

}  // namespace dn
