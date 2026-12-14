// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 34E (docs/commands/ai_freeform.md): "change a parameter, then measure". After a change the `nodes` answer says
// what the graph's results did: how many items, how big (each item's largest side, its area or length), and the
// extent of them all, before and after: "panels.Box: 96 items (unchanged); largest side 300..1300 -> 300..900".
// Which results: the outputs marked to watch (a node's "watch" setting: an output's name, or "*" for all of them; a
// template marks its own), else every output of the graph's last nodes (nothing linked out of them, shown).

#include <string>
#include <utility>
#include <vector>

#include "core/nodes/NodeGraph.h"
#include "opennurbs.h"

namespace dn::nodes {

struct OutputMeasure {
    NodeId node = 0;
    std::string output;  // the output's name
    std::string label;   // "panels.Box" (the node's name, else its id)
    int count = 0;       // items (empty items not counted)
    int geometry = 0;    // of which geometry (points count too)
    bool numbers = false;  // the items are numbers: lo..hi are their values
    double lo = 0, hi = 0;  // numbers: smallest and largest; geometry: each item's largest side
    double areaLo = 0, areaHi = 0;      // surfaces, polysurfaces, meshes (0 when none)
    double lengthLo = 0, lengthHi = 0;  // curves (0 when none)
    double total = 0;  // the sum of the areas (or of the lengths, or of the numbers)
    ON_BoundingBox box;  // all the geometry together
    bool computed = true;  // false: the node has not computed (an error or still dirty)
    std::string error;
};

// The outputs answers report: those marked to watch, else the last nodes' outputs that hold anything (at most `max`).
std::vector<std::pair<NodeId, std::string>> watchedOutputs(const Graph& g, size_t max = 8);
OutputMeasure measureOutput(const Graph& g, NodeId node, const std::string& output);
std::vector<OutputMeasure> measureWatched(const Graph& g);
// One line: "panels.Box: 96 items, largest side 300..1300, area 90000..1690000, extent 16500 x 100 x 11000".
std::string measureText(const OutputMeasure& m);
// One line saying what changed from `before` to `after` (the same output): "panels.Box: 96 -> 128 items; largest side
// 300..1300 -> 300..900; extent 16500 x 100 x 11000 -> 22500 x 100 x 11000", or "...: unchanged (96 items ...)".
std::string changeText(const OutputMeasure& before, const OutputMeasure& after);
// Whether anything measured differs (counts, ranges, totals, extent), to a relative 1e-9.
bool measuresDiffer(const OutputMeasure& a, const OutputMeasure& b);

// The changes between two measurings of the watched outputs (matched by node and output; outputs only in `after` are
// new, only in `before` gone).
// Card 44F: with `now` (the graph measured for `after`), an output only in `before` whose node is still there is measured
// again: left out when unchanged, else said as a change; "removed" when its node is gone.
std::vector<std::string> changeLines(const std::vector<OutputMeasure>& before, const std::vector<OutputMeasure>& after, const Graph* now = nullptr);

}  // namespace dn::nodes
