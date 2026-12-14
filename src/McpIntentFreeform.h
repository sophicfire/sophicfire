// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 34B (docs/commands/ai_freeform.md): MCP's `intent` tool, the free-form building ops: envelope (a closed shell
// lofted or swept through sections), blend and match (surface edges G1 / G2), rebuild and fair (lighter, smoother
// curves and surfaces within a deviation), floors (slabs cut from a mass by storey height, each floor's area),
// panelize (a double-curved surface into quad, planar-quad or triangle panels with joints, warp and types counted) and
// unroll (panels or strips laid flat with their cut sizes). Each runs existing commands (Loft, Sweep1, Cap, Rebuild,
// BlendSrf, MatchSrf, Fair, Contour, ExtrudeCrv, Panelize, UnrollSrf ...) one by one, as the client would, inside the
// window's plan: ONE undo step, a failing step takes it all back, dry_run=true leaves the model as it was.
//
// Kept apart from McpBridge.cpp and McpIntentPlace.cpp (the 33A / 33B ops) with its own table, so the cards of batch 34
// that add intent ops merge without touching each other; McpBridge merges the tables into one tool.

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "McpIntentPlace.h"  // IntentHost

namespace dnmcp::freeform {

// The tool's arguments these ops add (merged into the one intent tool's schema).
QJsonObject intentProperties();
// The ops' names.
QStringList opNames();
// describe_tool intent: each op with its arguments, what it does and an example.
QJsonArray opsDescribed();
// Arguments checked without the window: empty when fine, else the refusal ("error: ...").
QString argumentsError(const QJsonObject& args);
// Runs the intent; the answer as a tool result.
QJsonObject call(const IntentHost& host, const QJsonObject& args);
// The paragraph said to the client when it connects.
extern const char* const kInstructions;
// find_commands: the ops plain words ask for ("loft a shell", "cut floors", "panelize"), best first.
QStringList opsForQuery(const QString& query);

}  // namespace dnmcp::freeform
