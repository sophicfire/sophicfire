// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 34C (docs/commands/ai_freeform.md): MCP's `intent` tool, the SubD ops (organic modelling and organic hard
// surface): thicken, smooth, crease, subd_from_blocks, grow, bridge. Each says what is wanted by a SubD's id (or name),
// a face group's name (name_object), face or edge indices, or a condition (where=, as select_parts takes it); the window
// does it on the SubD's control net (core/SubDShape.h) and measures the result on its smooth surface. Like the other
// intents each is ONE undo step (inside the window's plan), dry_run=true does it on a copy and leaves the model as it was,
// and the answer gives the key numbers (wall thickness, faces made, box before and after).
//
// Kept apart from McpBridge.cpp and McpIntentPlace.cpp (cards 34A / 34B add their own ops) with its ops in one table.

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "McpIntentPlace.h"

namespace dnmcp {

// The SubD ops' names.
QStringList subdIntentOps();
// Their arguments for the merged tool's schema (name -> JSON schema).
QJsonObject subdIntentProperties();
// describe_tool intent: each op with its arguments, what it does and an example.
QJsonArray subdIntentOpsDescribed();
// Its paragraph of the instructions said to the client when it connects.
extern const char* const kSubDIntentInstructions;
// Runs the op (one undo step; dry_run on a copy); the answer as a tool result.
QJsonObject subdIntentCall(const IntentHost& host, const QJsonObject& args);
// Card 39J2: find_commands words for a cup / socket / opening (English or Chinese): the socket method as a few lines
// to put first in the answer ("" when the words do not ask for it).
QString subdSocketHintForQuery(const QString& query);

}  // namespace dnmcp
