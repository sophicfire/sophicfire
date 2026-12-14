// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 34E (docs/commands/ai_freeform.md): the `nodes` tool's parametric ops for MCP clients: build (a whole graph, or
// changes to one, in one call), template / templates (common parametric patterns with parameters), params (named
// sliders set, then measured and optionally baked again in place of the last bake), and subnets (Cluster) through MCP.
// Kept apart from McpBridge.cpp: it only calls extendNodesTool on the tool list it makes. The window's side is in
// MainWindowMcpNodes.cpp (mcpNodesBuild); the logic in core/nodes/GraphBuild.h and GraphMeasure.h.

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::nodesbuild {

// Adds the ops, their arguments and a paragraph on them to the `nodes` tool in `tools` (nothing when it is not there).
QJsonArray extendNodesTool(QJsonArray tools);
// Card 37A: the node templates that fit find_commands' words, as lines to put above the commands (empty: none fit).
QString templatesForQuery(const QString& query);

// Card 38C (docs/commands/batch38_nodes_from_gh.md): save_as path= saves the model as a .3dm at that path in one call
// (Full permission; DNURBS asks the user once, as SaveAs does, but no file window to drive). Its definition, its example
// for describe_tool, and its call (nothing for another tool); `ask` sends a request to the window (cmd "save_as").
QJsonObject saveAsTool();
extern const char* const kSaveAsExample;
extern const char* const kSaveAsExampleNote;
std::optional<QJsonObject> saveAsCall(const QString& name, const QJsonObject& args, const std::function<QJsonObject(const QJsonObject&)>& ask);

}  // namespace dnmcp::nodesbuild
