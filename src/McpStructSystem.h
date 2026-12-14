// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 52E (docs/commands/batch52_structure.md, "52E" item 2): MCP's `structure` tool, on the bridge's side: the
// structural-system assistant of batch 52 for AI clients, beside read_building. Concept only, to be confirmed by a
// structural engineer. The work is core/StructureTool.h's, through the window's cmd "struct_system"
// (MainWindowStructure.cpp); the answer is its text with the same numbers as JSON after it.
//
//   op=systems | suggest | funicular | layout | compare | diagram (see core/StructureTool.h)
//
// Read Only for systems, suggest, funicular, compare (worked out in memory) and diagram without a path; layout,
// compare draw=true and a diagram written to a file change the document or write a file (Modeling).
//
// Not the same as check's "structure" (card 39L: the model's part structure, relations and counts); that one is an
// entry of check's checks list, this is a tool of its own.

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::structsys {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::structsys
