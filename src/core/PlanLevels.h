// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Cards 35L-0 / 35L-A (docs/commands/ai_modeling_logic.md): MCP's plan with modeling levels. An AI client reading a
// reference image lists its steps by level first: relations (proportions, axes, how the big parts sit together) ->
// masses (each block and how it is formed) -> details (openings, grooves, panels, then fillets, large first) ->
// commands. Each step may say what it does, its product's name, its inputs as semantic selectors, its parameters (★:
// the ones changed often later), why, which steps it depends on, the ratios to check on the image and what is unsure.
// A dry run answers the whole layered table; a run can stop after one level (until_level) so the client checks it
// against the image before going on (from_level).
//
// No Qt: the MCP bridge (McpPlanLevels.cpp) reads the plan's arguments here, runs the flattened calls as plan always
// has, and names each step's product after the step.

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/Json.h"

namespace dn {

enum class ModelingLevel { Relations = 0, Masses = 1, Details = 2, Commands = 3 };

// "relations", "masses", "details", "commands" (any case; also 1 to 4); nothing when it is none of them.
std::optional<ModelingLevel> modelingLevelNamed(const std::string& name);
const char* modelingLevelName(ModelingLevel level);

struct PlanParam {
    std::string name, value;
    bool often = false;  // ★: changed often later
};

struct PlanStep {
    int number = 0;  // from 1
    std::optional<ModelingLevel> level;  // as given (unset: the step before's, see levelOf)
    std::string name;                    // its product's semantic name ("cup body")
    std::string what, why;
    std::vector<std::string> inputs, depends, unsure;
    std::vector<PlanParam> params;
    std::vector<std::pair<std::string, double>> ratios;  // to check on the image (view_proportions compare)
    int firstCall = 0, calls = 0;  // its calls in the flat list: [firstCall, firstCall + calls)
};

struct LayeredPlan {
    bool layered = false;  // steps given, or a call carried level / product / why ... (otherwise plan as before)
    std::vector<PlanStep> steps;
    json::Value calls = json::Value::array();  // the flat calls, the step fields taken off
    std::vector<int> stepOfCall;               // per call: its step's index (-1: none)
    std::vector<std::string> notes;            // order and naming notes (level going back, fillets early ...)
    std::optional<ModelingLevel> from, until;  // from_level, until_level
};

// Reads a plan's arguments: `steps` (each {level, name, what, inputs, params, why, depends, ratios, unsure, calls}) or
// `calls` whose items may carry the same fields (the product's name as "product": a call's "name" is the tool's own,
// as name_object's), and from_level / until_level. Nothing, with `why`, when they are not readable.
// Card 37D: `toolTakes(tool, key)` says whether the call's tool takes an argument of that name: then it is the call's
// argument ("params" on nodes), not a step field; a call given as {tool, arguments: {...}} keeps every field beside them
// as a step field. Without it every step field is one.
using ToolTakesArgument = std::function<bool(const std::string& tool, const std::string& key)>;
std::optional<LayeredPlan> readLayeredPlan(const json::Value& args, std::string* why, const ToolTakesArgument& toolTakes = {});
// Card 37D: no details step among the steps (a plan by levels keeps the level: "none" when there are no details).
bool layeredPlanLacksDetails(const LayeredPlan& plan);
// Card 39X: a plan by levels that builds starts from what the thing is: its structure level (kind, symmetry, parts,
// relations), in this plan or kept with the model. A run (mode=run, with or without until_level) without one is refused:
// the error's text for the AI client, with the shortest right example. A preview is let through with a hint (`hint`).
// Empty when the plan is fine (not by levels, no calls, or a structure there).
struct StructureNeed {
    std::string error;  // refuse the plan with this
    std::string hint;   // say this in a preview's answer
};
StructureNeed layeredPlanStructureNeed(const LayeredPlan& plan, bool run, bool structureGiven, bool structureKept);
// A step's level: its own, else the step before's, else commands.
ModelingLevel levelOf(const LayeredPlan& plan, size_t step);
// Whether call `call` (0-based) runs: its step's level within from_level .. until_level.
bool layeredCallRuns(const LayeredPlan& plan, size_t call);
// The layered table for the answer: steps grouped by level (# / what / product / inputs / params / why / depends /
// calls), the ratios to check, what is unsure, the notes, and which levels run.
std::string layeredPlanTable(const LayeredPlan& plan);
// The ratios every step listed, as view_proportions takes them ({"whole.w/whole.h": 0.6, ...}); empty when none.
std::string layeredPlanRatios(const LayeredPlan& plan);
// The first level after `until`, when calls of it were not run (to continue with from_level).
std::optional<ModelingLevel> nextLevelAfterStop(const LayeredPlan& plan);

// `args` with every string that is "$<name>" for a named product replaced by its id (a whole string becomes the number;
// within text, as in "SelID $cup body", the words are replaced). Longer names are tried first.
json::Value resolveProductNames(const json::Value& args, const std::map<std::string, long long>& named);

}  // namespace dn
