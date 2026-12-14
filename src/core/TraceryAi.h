// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47F (docs/commands/tracery.md section 17): tracery for AI clients.
//   - The four-stage spec as one: a solid's, pattern's, design's or graph's whole chain read at once (the cell's steps and
//     roots, the motif's values, the pattern's field / cut / map, the solid's method), and changed one field at a time;
//     only what lies downstream of the field is made again (the answer says which stages changed and which stayed).
//   - Relations: whether the construction's tangencies hold (each touch and tangent step measured), the symmetry the
//     centre lines have (the largest rotation order and the mirror axes that leave them as they are, against the order
//     the products claim) and whether the bars keep their width (every edge of every opening at its centre line's half
//     width).

#include <optional>
#include <string>
#include <vector>

#include "core/TraceryBars.h"

namespace dn {
class Document;
using ObjectId = std::uint64_t;
}  // namespace dn

namespace dn::json {
struct Value;
}

namespace dn::tracery {

// ---- relations (pure: a graph worked out, and the bars' loops when there are)
struct TangencyCheck {
    std::string step;   // the step (a touch, tangent, touching or arcto step)
    std::string with;   // what it touches
    std::string kind;   // external, internal, line, point
    double error = 0;   // how far from touching (model units)
    bool holds = true;
};
struct SymmetryCheck {
    Vec2 centre;
    int order = 1;          // the largest n for which a turn of 360/n leaves the centre lines as they are
    int claimed = 0;        // the order the products claim for the whole (their arrays' counts about one centre; 0: none)
    int mirrors = 0;        // mirror axes through the centre that leave them as they are
    double error = 0;       // the claimed order's largest deviation
    bool holds = true;      // the claimed order (when any) holds
};
struct BarCheck {
    double width = 0;          // the bar width asked for (the widest centre line's 2 × half width)
    double narrowest = 0;      // the narrowest bar measured on the openings' edges
    double worst = 0;          // the most an edge comes closer to its centre line than the half width (the bar thinner)
    double wider = 0;          // the most an edge lies farther off (an opening used up, a mitre's corner): only wider
    int samples = 0;
    int vanished = 0;          // openings too small for the bar
    bool holds = true;
};
std::vector<TangencyCheck> checkTangencies(const Graph& g, const Evaluation& e, double tol);
SymmetryCheck checkSymmetry(const Graph& g, const Evaluation& e, double tol);
BarCheck checkBars(const std::vector<ProductCurve>& skeleton, const std::vector<double>& halfWidths, const std::vector<BarLoop>& loops,
                   double tol, bool flush = false);

// The relations of a graph, design, pattern or solid by name (or of the one an object belongs to: data {id}), as
// {name, kind, holds, tangency {count, holding, worst, steps: [...]}, symmetry {...}, bars {...}, summary}.
json::Value relationsCall(const Document& doc, const std::string& name, double tol, std::string& why, ObjectId id = 0);

// ---- the four-stage spec
// {name, chain: [graph, (design), (pattern), (solid)], graph {name, roots {...}, text, ok, failed}, design {count, size, ...}
// (a motif design), pattern {cell, field {...}, cut {...}, map, ...}, solid {source, method, ...}}.
json::Value specJson(const Document& doc, const std::string& name, std::string& why);
// Changes given by stage, upstream first, in one undo step: {roots: {R: 120}, lines: ["F = ..."], design: {count: 6},
// pattern: {...} | field: {...} | cut: {...} | map: {...}, solid: {...}}. Answers {changed: [fields], recomputed:
// [stages whose objects were made again], kept: [stages left as they were], spec: specJson after}.
json::Value setSpecCall(Document& doc, const std::string& name, const json::Value& data, std::string& why);

}  // namespace dn::tracery
