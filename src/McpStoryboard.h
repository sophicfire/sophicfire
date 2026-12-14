// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39X2 (docs/commands/batch39_plan.md, "39X2 建模思路面板"): MCP's storyboard tool, on the bridge's side. It reads
// and writes the modeling-strategy storyboard kept with the model (core/Storyboard.h) through the window's cmd
// "storyboard" (MainWindowStoryboard.cpp), and waits for the user's answer (confirm, hand over, build up to a frame).

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

namespace dnmcp::storyboard {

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
// What the answer says of a board (its JSON as the window keeps it, results only flagged): state first, what the user
// changed, each frame with its lines, the joins.
QString summary(const QJsonObject& board);

}  // namespace dnmcp::storyboard
