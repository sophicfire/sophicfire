// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35B (docs/commands/arch_objects_semantics.md): MCP's `intent` tool, the architecture ops: levels, walls, room,
// door, window, windows, slab, stair, roof, set (change an architecture object's parameters), name_many (name many
// objects by a rule) and layout (a room programme placed as one arrangement). Each makes or changes card 35A's objects
// in the window (control channel cmd "arch", src/MainWindowMcpArch.cpp, core/arch/ArchIntent.h) inside the window's
// plan: ONE undo step, a failure takes everything back, dry_run=true does it on a copy and leaves the model as it was.
// The answers give what was measured (areas, risers, window-to-wall ratios ...) and, from card 35C's reading of the
// building, every number that moved, before -> after.
//
// Kept apart from McpBridge.cpp with its ops in one table, as McpIntentHard.cpp (34D) and McpIntentSubD.cpp (34C).

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "McpIntentPlace.h"  // IntentHost

namespace dnmcp::arch {

QStringList opNames();
QJsonObject intentProperties();
QJsonArray opsDescribed();
QString argumentsError(const QJsonObject& args);
QJsonObject call(const IntentHost& host, const QJsonObject& args);
extern const char* const kInstructions;

}  // namespace dnmcp::arch
