// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47A (docs/commands/tracery.md): construction step graphs kept in a document. Each graph is the document text
// "DNURBS.Tracery.<name>" (its JSON, core/Tracery.h), saved in the 3dm file as a document user string and changed as an
// undoable change. Its products are ordinary curve objects (exact rational arcs and lines) carrying the user text
// "DNURBS.Tracery" = "<graph>|<curve key>", so applying the graph again replaces them in place (same ids, layers,
// colours), adds new ones and removes those it no longer makes, all in the same undo step as the graph's text. A curve
// whose product failed keeps its last valid geometry.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/Tracery.h"

namespace dn {
class Document;
using ObjectId = std::uint64_t;
}  // namespace dn

namespace dn::tracery {

inline constexpr const char* kTextPrefix = "DNURBS.Tracery.";
inline constexpr const char* kObjectKey = "DNURBS.Tracery";

std::vector<std::string> graphNames(const Document& doc);
std::optional<Graph> loadGraph(const Document& doc, const std::string& name, std::string* why = nullptr);

struct ApplyResult {
    Graph graph;  // as kept (with `last` updated)
    Evaluation eval;
    int added = 0, replaced = 0, removed = 0, kept = 0;  // kept: curves of failed or blocked products left as they were
    std::vector<ObjectId> objects;                       // the product curves now there, in the graph's order
    std::string summary;                                 // a line for the command history
};
// Works the graph out and keeps it (its text and product curves) in one undo step named `step` (or as part of the open
// one). The graph's name must be a usable name.
ApplyResult applyGraph(Document& doc, Graph g, const std::string& step, int layer = -1);
// The graph and its curves removed (one undo step). False when there is no such graph.
bool deleteGraph(Document& doc, const std::string& name, const std::string& step);
// Card 47B: explode to NURBS, one way. The graph is removed and its curves stay as plain curves (their tracery tag
// gone), so nothing works them out again; one undo step. The number of curves let go, or -1 when there is no such graph.
int explodeGraph(Document& doc, const std::string& name, const std::string& step);
// The objects carrying a graph's curves: (id, curve key), in document order.
std::vector<std::pair<ObjectId, std::string>> productObjects(const Document& doc, const std::string& name);
// The graph named in an object's user text (empty when none), and the curve key.
std::pair<std::string, std::string> productOf(const Document& doc, ObjectId id);
// The 3dm file: each graph's text as the document user string of its key (the document text keeps DNURBS's own keys
// out of the file, so the graphs are written and read here; core/File3dm).
void writeGraphs(const Document& doc, ONX_Model& model);
void readGraphs(Document& doc, const ONX_Model& model);
// For the command line: each step's line and its status ("ok", "FAILED: why", "blocked by X"), then the products.
std::string report(const Graph& g, const Evaluation& e);

}  // namespace dn::tracery
