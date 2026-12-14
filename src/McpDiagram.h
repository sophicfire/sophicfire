// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 41C (docs/commands/diagram.md): MCP's diagram tool, on the bridge's side. Architectural step diagrams in the
// user's diagram grammar, drawn from the real model: one tile or a set (from the storyboard's frames, the model, or given
// groups of objects), roles set on objects, exported; the answer is the picture and the grammar's checks. The window
// does the work (cmd "diagram", MainWindowMcpDiagram.cpp).

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

namespace dnmcp::diagram {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
struct Example {
    const char* tool;
    const char* arguments;
    const char* note;
};
const std::vector<Example>& examples();
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::diagram
