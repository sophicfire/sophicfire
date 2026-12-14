// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 31A (docs/commands/ai_native_plan_check.md): MCP's plan tool runs a list of tool calls as one step (or previews
// them on a copy of the model); each call may carry an `expect`, what the step should have made. This checks one step's
// expect against what the step did, and reads the "$N" references a later call makes to an earlier call's new objects.
// No Qt: the MCP bridge measures the step (objects new, changed, removed; each one's kind, box, closed, valid, volume)
// and hands the numbers here.

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/nodes/Json.h"

namespace dn {

// One object a step made or changed, as get_object tells it.
struct PlanObjectFacts {
    long long id = 0;
    std::string kind;                 // Brep, Extrusion, Mesh, SubD, NurbsCurve ...
    bool hasBox = false;
    double min[3] = {0, 0, 0}, max[3] = {0, 0, 0};
    std::optional<bool> closed, valid;  // not known for every kind
    std::optional<double> volume, area;
};

// What one step did: how many objects are new, changed and removed, and the ones it is checked on.
struct PlanStepFacts {
    int made = 0, changed = 0, removed = 0;
    // The objects an expect is checked on: the step's new ones, or (none new) the ones it changed, or the object an
    // expect's "id" names (the bridge reads that one).
    std::vector<PlanObjectFacts> targets;
};

// The fields an expect may have, in the order they are told.
const std::vector<std::string>& planExpectFields();

// The expect's fields that do not hold, one line each ("size: 40 x 20 x 5, wanted 40 x 20 x 6 (tol 0.01)"); a field it
// does not know, or of the wrong kind, is a line too. Empty: every field holds. Numbers in model units; size, min and max
// within tol (default 0.01), volume and area within tol or 0.1% of the wanted value, whichever is larger. With several
// objects checked: size, min and max are of the box round them all, volume and area their sum, and kind, closed and
// valid hold for every one.
std::vector<std::string> planExpectMismatches(const json::Value& expect, const PlanStepFacts& facts);

// A reference to an earlier call's new object: "$2" (call 2's first new object) or "$2.1" (its second), calls counted
// from 1. Nothing when `text` is not one.
std::optional<std::pair<int, int>> planIdReference(const std::string& text);

// `args` with every string that is exactly a reference ("$2", "$2.1"), at any depth, replaced by that object's id
// (`made[call - 1][index]`). A reference to a call not run yet, or to a new object it did not make, sets `why` and is
// left as it was.
json::Value planResolveReferences(const json::Value& args, const std::vector<std::vector<long long>>& made, std::string* why);
// In typed text (run_command's command, send_input's text): each word that is exactly a reference replaced by the id
// ("SelID $1" -> "SelID 7"); the rest as it was.
std::string planResolveWords(const std::string& text, const std::vector<std::vector<long long>>& made, std::string* why);

}  // namespace dn
