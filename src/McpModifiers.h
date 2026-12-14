// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 62A (docs/commands/batch62_live_modeling.md, "62A 修改器堆栈"): MCP's `modifiers` tool, on the bridge's side. An
// object's modifier stack (core/Modifiers.h): its base and the layers on it (Bend, Twist, Taper, Cage, Flow, Shell, Mirror,
// Repeat, RadialRepeat, RepeatAlongCurve, Smooth, Fillet, Chamfer), each with named values an AI changes instead of
// building the geometry again. The window does the work (cmd "modifiers", MainWindowModifiers.cpp).

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::modifiers {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::modifiers
