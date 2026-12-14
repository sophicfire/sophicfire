// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 33B (docs/commands/ai_native_intents.md): MCP's `intent` tool, the placement ops (place, drop, gap, align,
// distribute, pattern, respace, mirror). One call says what is wanted by ids, faces, edges, features and names; the
// bridge reads what it needs from the window, works out the numbers (core/IntentPlace.h) and runs existing commands
// (Move, Rotate3D, Copy, Mirror, CopyHole, MoveHole, ArrayHolePolar, DupFaceBorder, Boss ...) one by one, as the single
// tools do, inside the window's plan (MainWindowMcpPlan.cpp): the whole intent is ONE undo step, a failing step takes
// everything back, and dry_run=true runs it on a copy and leaves the model as it was. The answer lists the new and
// changed objects and the commands the intent ran.
//
// Kept apart from McpBridge.cpp with its ops in one table (intentOps below), so the part-feature ops of card 33A can
// be merged into the same tool.

#include <functional>

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace dnmcp {

// What the intent needs from the bridge: one request to the window, and one MCP tool called as the client calls it.
struct IntentHost {
    std::function<QJsonObject(const QJsonObject&)> ask;
    std::function<QJsonObject(const QString&, const QJsonObject&)> call;
};

// The tool's definition for tools/list.
QJsonObject intentTool();
// Its paragraph of the instructions said to the client when it connects.
extern const char* const kIntentInstructions;
// describe_tool intent: every op with its arguments, what it does and an example (the examples are run by
// tests/mcp/test_intent_place.py).
QJsonArray intentOpsDescribed();
// The example shown as the tool's own (the first op's).
QJsonObject intentExample();
// Arguments checked without the window: empty when fine, else the refusal ("error: ...").
QString intentArgumentsError(const QJsonObject& args);
// Runs the intent; the answer as a tool result (content text, isError).
QJsonObject intentCall(const IntentHost& host, const QJsonObject& args);

}  // namespace dnmcp
