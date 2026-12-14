// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// How much one recompute may do before it stops (docs/commands/node_editor_gh.md, card N-A, decision 2): a node that
// would make too many results, a recompute that would hold too many objects, a node that pushes DNURBS's memory over a
// limit or runs too long is stopped and turns red, saying what it would have made and how such graphs are usually fixed.
// The Evaluator checks them (Evaluator.cpp); the node editor keeps them in its settings, MCP reads and sets them
// (nodes op=limits).

#include <string>

namespace dn::nodes {

struct RunLimits {
    long long runs = 100000;    // results one node may make in one run (its runs: every branch × item pairing)
    long long objects = 20000;  // geometry objects the graph may hold after a recompute (each object counted once)
    double memoryMB = 2048;     // a node that pushes DNURBS's memory above this stops
    double seconds = 60;        // one node may compute this long
    bool operator==(const RunLimits&) const = default;
};

// The limits in use (every evaluator, every thread).
RunLimits runLimits();
// Sets them; values at or below zero keep the one in use. Returns the limits now in use.
RunLimits setRunLimits(const RunLimits& limits);

// The usual ways out of a graph that makes too much (English; translated where it is shown).
std::string limitFixes();
// Card N-G1: the ways out when one run on one object makes too much (a 526,112-face mesh taken apart): grafting and
// flattening do not help there.
std::string limitFixesOneObject();

// Card N-G1: before a run takes one object apart into `values` values (`objects` of them new geometry objects): false,
// and an error naming `what` and the size, when that alone is over the limits (ten times the results limit for values,
// the objects limit for objects). Checked before anything is made, so nothing big is allocated and thrown away.
bool fitsOneRun(long long values, long long objects, const std::string& what, std::string& error);

}  // namespace dn::nodes
