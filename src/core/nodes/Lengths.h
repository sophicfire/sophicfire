// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 46A (docs/commands/batch46_plan.md, docs/commands/procedural_architecture.md "单位"): one unit rule for the
// architecture, site, terrain, recipe and environment nodes.
//
//   - A length typed into one of these nodes (or linked into it) is in the model's units, like every other node and
//     command. Geometry and points are always in the model's units.
//   - Defaults are written in metres and converted: in a millimetre model the default storey height is 3200, the
//     terrain cell 1000. An input whose default is one of these shows -1 ("-1 = 3.2 m"); 0 keeps its own meaning
//     ("0 = by the function", "0 = none").
//   - Every such node has the input Metre: 0 (the default) = lengths in the model's units; 1 = the numbers typed into
//     this node are metres (12 is 12 m in any model); any other k = k typed units make a metre (1000: millimetres).
//   - Built-in sizes (tolerances, a road's corner merge, a ray's offset off a face) follow the model's units too.
//   - A node saved before 46A (its file has no "lengths" mark) keeps computing exactly what it did: it is marked
//     props "units" = "before46A", its unset inputs whose defaults became -1 get their old values, and it is run as
//     before (no conversion at all).
//
// A kind takes the rule by withLengths(kind, spec); inside its run lengths() says the scales.

#include <string>
#include <utility>
#include <vector>

#include "core/nodes/NodeGraph.h"

namespace dn::nodes {

struct Lengths {
    double model = 1;     // model units in one metre (1000 in a millimetre model)
    double typed = 1;     // a length typed into the node, times this, is in model units
    double metre = 1;     // model units in one metre for defaults and built-in sizes (1 on a node saved before 46A)
    double metreInput = 0;  // the node's Metre input
    bool legacy = false;  // saved before 46A: run as before
    // A built-in size given in metres, in model units.
    double operator()(double metres) const { return metres * metre; }
};

// The scales of the node being run (inside a kind made with withLengths); outside one all 1.
const Lengths& lengths();

enum class LengthMode {
    Model,         // length inputs arrive in model units
    Metres,        // length inputs arrive in metres (the kind multiplies by lengths().model itself)
    WorkInMetres,  // the whole run in metres: geometry in scaled by 1 / model, lengths in metres, geometry out scaled back
};

struct LengthInput {
    const char* name;
    double metres = -1;    // the default in metres used when the input is below 0 (-1); below 0 here: no default
    int power = 1;         // 2 for an area
    double least = 0;      // a plausible value in metres (more than 0 and less than this is refused); 0: no check
    double most = 0;       // a plausible value in metres (more than this is refused); 0: no check
    const char* what = nullptr;  // "a road" ... for the message
};

struct LengthSpec {
    LengthMode mode = LengthMode::Model;
    std::vector<LengthInput> inputs;
    // WorkInMetres: attributes on the geometry in and out that are lengths (1) or areas (2) and number outputs (by name).
    std::vector<std::pair<std::string, int>> attributes;
    std::vector<std::pair<std::string, int>> outputs;
};

// The kind takes the rule: inputs listed with a default get -1 as their default (their old default kept for nodes
// saved before 46A), the Metre input is added at the end when the kind has none, and its run is wrapped.
void withLengths(NodeKind& k, LengthSpec spec);
bool usesLengthRule(const std::string& kind);

// The file side: graphs written since 46A carry root "lengths": "model"; a node of a rule kind read from a file
// without it is marked and given its old defaults.
constexpr const char* kLengthsMark = "lengths";
constexpr const char* kLegacyUnitsProp = "units";
constexpr const char* kLegacyUnitsValue = "before46A";
void markBefore46A(Node& n);

// Card 46A: values given in metres (node prop "metres" = "X Size,Y Size", as the node examples carry) converted to the
// model's units (times `modelPerMetre`); the prop is dropped. How many values changed.
int convertMetreValues(Graph& g, double modelPerMetre);

// "millimetres", "metres" ... for messages.
std::string lengthUnitWord(double modelPerMetre);

}  // namespace dn::nodes
