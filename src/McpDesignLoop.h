// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 55 (docs/commands/batch55_plan.md): MCP's `design_loop` tool, on the bridge's side. The AI tries a design
// itself: op=sweep builds every variant of a set of calls (values put in from params) on a copy of the model, one dry-run
// plan each (taken back: the model, its undo history and revision as they were), measures each (core/DesignLoop.h,
// the window's cmd design_loop), ranks them by the AI's goals, and answers a table and a contact sheet. The sweeps stay
// for the session (op=list, op=score, op=sheet); op=keep builds the chosen variants for real as design options (51C, one
// undo step); op=rationale writes the AI's reasons into the document and op=report gives the written record.

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

namespace dnmcp::designloop {

struct PlanOutcome {
    int failedAt = 0;  // the call that failed, from 1 (0: none; -1: the plan was refused before it began)
    QString why;       // its reason
    QString text;      // the plan's answer
};

struct Host {
    std::function<QJsonObject(const QJsonObject&)> ask;              // the window
    std::function<QJsonObject(const QString&, const QJsonObject&)> call;  // another MCP tool
    // Runs calls as a plan (dry: on a copy, taken back; else one undo step, or nested in a plan begun with a label);
    // `before` is called just before it ends, with every object the calls made (in order) and the failing call (0: none).
    std::function<PlanOutcome(const QJsonArray& calls, bool dry, const QString& label,
                              const std::function<void(const std::vector<long long>& made, int failedAt)>& before)>
        plan;
};

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Host& host, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::designloop
