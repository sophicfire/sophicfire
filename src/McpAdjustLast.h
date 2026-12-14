// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 71C (docs/commands/batch71_blender_unreal.md, "71C 调整上一步"): MCP's `adjust_last` tool, on the bridge's side.
// Without options: the values of the step just done (Read Only). With options={"Radius": 2}: the step undone and run again
// with the same picked input and the new values, as its one undo step; the answer gives the result's size and check. The
// window does the work (cmd "adjust_last", MainWindowAdjustLast.cpp, core/AdjustLast.h).

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::adjust {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::adjust
