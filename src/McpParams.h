// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 62C (docs/commands/batch62_live_modeling.md, "62C 活的参数关系"): MCP's `params` tool and the kept relations of
// `relations` (op=keep | release | list_kept), on the bridge's side. The document's named parameters, their expressions
// and drivers, what they are linked to (modifier values, history values, node sliders, transforms), and constraints
// between objects (core/LiveParams.h). The window does the work (cmds "params" and "constraints", MainWindowParams.cpp).

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::params {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool (or relations without a constraint op).
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);
// The properties relations' schema gains for its constraint ops.
QJsonObject relationsProperties();

}  // namespace dnmcp::params
