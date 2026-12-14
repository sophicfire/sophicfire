// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 51C (docs/commands/batch51_light_bim.md, "51C 设计选项"): MCP's `design_options` tool, on the bridge's side.
// Several schemes in one file (core/DesignOptions.h): option groups, objects put into options, the primary one switched,
// the comparison table (one column an option, the schedule's numbers) and the comparison image (one tile an option, the
// diagram grammar; or side by side as the active viewport draws them), accept (keep one, delete the others: an undo
// step, at the permission the user gave). The window does the work (cmd "options", MainWindowDesignOptions.cpp).

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::options {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::options
