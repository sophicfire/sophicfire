// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card NODEAI (docs/commands/nodes_for_ai.md): what the `nodes` tool needs to answer an AI client well, kept in the core
// so it can be tested without the window:
// - names that are nearly right ("did you mean ..."): nodes, ports, ops;
// - ports matched in any case ("points" is Points), and a node's only output or input taken when none is named;
// - a link between types that do not convert said as a warning, not found out later as an empty input;
// - after a change, only the nodes it touched listed: each node's fingerprint before and after (its compute count, its
//   inputs, links, settings, errors), compared.

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include "core/nodes/NodeGraph.h"

namespace dn::nodes {

// ---- near names -------------------------------------------------------------------------------------------------------
// A word as names are compared: lower case, spaces, '_' and '-' left out ("Point Count", "point_count" -> "pointcount").
std::string nameKey(const std::string& s);
// The candidates nearest `want` (case and spaces ignored; a candidate that starts with or contains it comes first, then
// by edit distance), at most `most`, none farther than about a third of the word. Each candidate once, as written.
std::vector<std::string> nearestNames(const std::string& want, const std::vector<std::string>& candidates, size_t most = 3);
// " (did you mean Points or Point?)", or empty when nothing is near.
std::string didYouMean(const std::string& want, const std::vector<std::string>& candidates);

// ---- ports ------------------------------------------------------------------------------------------------------------
// The port of `k` (an output when `output`) that `given` names: as written, else the one whose nameKey is the same (any
// case, spaces). Empty `given`: the kind's only port on that side, when it has one. Empty and `why` when none fits ("Divide
// Curve has no input \"Pts\" (its inputs: Curve, Count; did you mean ...)").
std::string resolvePort(const NodeKind& k, bool output, const std::string& given, std::string* why);

// ---- link types -------------------------------------------------------------------------------------------------------
// How values of type `from` reach an input of type `to`: All (the same type, Any, or every sample converts), Some (some
// do: a curve into a Point input does not, a point object does), None (none: the input gets nothing).
enum class TypeFit { All, Some, None };
TypeFit typeFit(Type from, Type to);
// A warning for a link from an output of type `from` into an input of type `to`, empty when every value converts.
// `fromText` / `toText` name the ports ("3.Points", "5.Count").
std::string linkTypeWarning(Type from, Type to, const std::string& fromText, const std::string& toText);

// ---- what a change touched --------------------------------------------------------------------------------------------
// A node as it is now, as text: how many times it has been computed, whether it waits to be, its inputs' own values and
// links, modifiers, settings, flags (preview, bypass, frozen), its error, warnings and notes. Two fingerprints differ when
// the node was computed again or anything an answer shows of it changed.
std::string nodeFingerprint(const Graph& g, const Node& n);
std::map<NodeId, std::string> graphFingerprints(const Graph& g);
struct GraphChanges {
    std::vector<NodeId> changed;  // new nodes, and nodes whose fingerprint differs (in graph order)
    std::vector<NodeId> removed;  // in `before` and gone now
    size_t unchanged = 0;         // nodes there before and after, the same
};
GraphChanges graphChanges(const std::map<NodeId, std::string>& before, const Graph& after);

// Card NODEOPT (docs/commands/node_benchmark.md, 2026-12-23): which of the nodes a change touched an answer lists when
// there are many. A value changed at the head of a chain of 200 computes every node after it again, and 200 rows say
// nothing the changed node, the troubled ones and the end of the chain do not. With `allUpTo` touched nodes or fewer,
// all are listed (as before). With more, listed are: the nodes the call names (`named`), new nodes, nodes whose own
// settings changed (a value, a link, a modifier, a setting, a flag), the first `most` with an error or warnings (or
// still waiting to be computed), and the ends (nothing takes their outputs), `most` of them less the changed ones (at
// least four). The other troubled ones are `troubled`; the rest, computed again with no error or warning, `quiet`:
// both are said as a count and their ids.
constexpr size_t kTouchedAllUpTo = 40, kTouchedMost = 12;
struct TouchedRows {
    std::vector<NodeId> listed;    // in graph order
    std::vector<NodeId> troubled;  // an error or warnings, beyond the ones listed; in graph order
    std::vector<NodeId> quiet;     // computed again, nothing else to say; in graph order
};
TouchedRows touchedRows(const std::map<NodeId, std::string>& before, const Graph& after, const std::vector<NodeId>& changed,
                        const std::vector<NodeId>& named, size_t allUpTo = kTouchedAllUpTo, size_t most = kTouchedMost);
// 2026-12-25 (roadmap 16, item 5): the rows of a whole graph's state (nodes op=state). A graph of up to `allUpTo`
// nodes: every node. A larger one: the nodes with an error, warnings or still waiting (at most `most`), the starts
// (nodes no link feeds: the sliders and other inputs; at most `most`) and the ends (nodes nothing takes an output of:
// the results; at most `most`); the others are `rest`, said as a count, their ids and how many there are of each kind
// (`kinds`, most first). (Not the previewed ones: a node's preview is on from the start, so nearly all are.)
constexpr size_t kStateAllUpTo = 60, kStateMost = 20;
struct StateRows {
    std::vector<NodeId> listed;                            // in graph order
    std::vector<NodeId> rest;                              // not listed; in graph order
    std::vector<std::pair<std::string, size_t>> kinds;     // the kinds of `rest`, most first
    size_t troubled = 0, starts = 0, ends = 0;  // how many of each there are in the graph
};
StateRows stateRows(const Graph& g, size_t allUpTo = kStateAllUpTo, size_t most = kStateMost);
// Ids as ranges: "4-190, 193, 200-204" (sorted, each once; at most `most` ranges, then " ...").
std::string idRanges(std::vector<NodeId> ids, size_t most = 20);

}  // namespace dn::nodes
