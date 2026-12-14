// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 62D (docs/commands/batch62_live_modeling.md, "62D 场"): MCP's `fields` tool, on the bridge's side. Field objects
// (core/Fields.h): layered falloffs giving every point a value 0..1 (sphere, box, linear, radial, distance to a curve or
// an object, noise, a picture), sampled at points, and used as a mask on a modifier layer. The window does the work (cmd
// "fields", MainWindowFields.cpp).

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::fields {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::fields
