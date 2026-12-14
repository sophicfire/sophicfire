// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 33A (docs/commands/ai_native_intents.md, pillar 4 of docs/AI原生路线.md): MCP's intent tool. An AI client says
// what it wants ("a D6 hole through the middle of face 5", "round the rim of hole 0 by 1", "cut it in half and keep the
// top") and DNURBS works out the coordinates. Each intent is expanded here into calls of the existing MCP tools
// (run_command, send_input, select, select_parts) that run existing commands (RoundHole, FilletEdge, Cylinder,
// BooleanUnion, Shell, Plane, BooleanSplit, Delete ...); the bridge runs them one by one as plan does (one undo step, all
// taken back when one fails, previewed on a copy with dry_run) and answers which calls they were.
//
// Positions are given by index or name, never coordinates the client has to work out: an object by id or name, a face
// by index (list_faces) or name (name_object), a feature by number (list_features). Each op's arguments are in
// intentOps() (describe_tool intent lists them with an example each; a test runs the examples).
//
// An op may need what its first calls made before it can say the rest (cut_plane: which pieces lie above the plane):
// then `more` is set and the bridge asks again with stage + 1 and every call's new objects. No Qt.

#include <string>
#include <vector>

#include "core/Document.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn {

// ---- the ops and their arguments (the bridge's schema, describe_tool and the argument check read these)
struct IntentArg {
    const char* name;
    const char* type;  // JSON schema type: number, integer, boolean, string, array, object
    const char* what;
};
struct IntentOp {
    const char* op;
    const char* what;
    std::vector<IntentArg> args;      // besides op and dry_run, which every op takes
    std::vector<const char*> needs;   // what it must be given, as text ("diameter", "depth or through")
    const char* example;              // the tool's arguments as JSON (op included)
    const char* exampleNote;          // what the example does (on a 40 x 30 x 10 box, id 1, made first)
};
const std::vector<IntentOp>& intentOps();
const IntentOp* intentOp(const std::string& op);
// Every argument any op takes, each once with its type and what it is (for the tool's schema); op and dry_run first.
std::vector<IntentArg> intentAllArguments();
// The ops find_commands mentions for plain words ("hole", "drill", "cut in half", "hollow"), best first; none for words
// no op is about.
std::vector<const IntentOp*> intentOpsForQuery(const std::string& query);
// "error: ..." when the op is unknown or an argument is not one this op takes (naming the op's own); empty when fine.
std::string intentArgumentError(const json::Value& args);

// ---- the expansion
struct IntentStep {
    std::string tool;  // an MCP tool: run_command, send_input, select, select_parts
    json::Value args;  // its arguments; "$N" / "$N.i" name call N's new objects (calls counted from 1 over all stages)
};
struct IntentExpansion {
    std::vector<IntentStep> steps;
    std::string summary;  // a short line for the undo step and the answer ("hole D6 through, face 5 of 1")
    std::string why;      // refused: nothing is run (the client is told why)
    bool more = false;    // ask again (stage + 1) once these steps have run
    std::vector<std::string> notes;  // said with the answer (where the hole went, which pieces were kept)
    json::Value carry;    // with more: handed back at the next stage (what this stage worked out, e.g. the plane)
};

// The calls for the intent `args` (op and its arguments) on `doc`. Points typed in the calls are in `cplane`'s
// coordinates (the plane commands typed through MCP use). `stage` counts from 0; `made` is each call run so far's new
// objects, in order (empty at stage 0); `carry` the last stage's carry.
IntentExpansion expandIntent(const Document& doc, const json::Value& args, const ON_Plane& cplane, int stage,
                             const std::vector<std::vector<long long>>& made, const json::Value& carry = {});

}  // namespace dn
