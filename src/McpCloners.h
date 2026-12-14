// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 62E (docs/commands/batch62_live_modeling.md, "62E 克隆器和效果器"): MCP's `cloners` tool, on the bridge's side.
// Cloner objects (core/Cloner.h): sources laid out by a mode (linear, radial, grid, honeycomb, along a curve, on a
// surface, on an object), drawn as block instances, changed by effectors (the modifiers tool on the cloner's id). The
// window does the work (cmd "cloners", MainWindowCloners.cpp).

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::cloners {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::cloners
