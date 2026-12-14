// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74B (docs/commands/batch74_design_moves_library.md, "74B"): MCP's find_moves, describe_move (Read Only, answered
// in the bridge from the built-in library, core/arch/DesignMoves.h) and apply_move (Modeling: the window runs it in its
// document as one undo step, core/arch/DesignMovesApply.h).

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

namespace dnmcp::designmoves {

QJsonArray tools();
// The tool's answer, or nothing when `name` is another tool. `ask` reaches the window.
std::optional<QJsonObject> call(const QString& name, const QJsonObject& args, const std::function<QJsonObject(const QJsonObject&)>& ask = {});

// describe_tool's examples.
struct Example {
    const char* tool;
    const char* arguments;
    const char* note;
};
const std::vector<Example>& examples();

}  // namespace dnmcp::designmoves
