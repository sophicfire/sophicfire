// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 51B (docs/commands/batch51_light_bim.md, "51B 实时明细表"): MCP's `schedule` tool, on the bridge's side. The
// same table and target checks as the Schedule panel (core/arch/Schedule.h), through the window's cmd "schedule"
// (MainWindowSchedule.cpp): op=read (the numbers, the floors, each target passing or by how much it is missed), op=set
// (targets and the site, kept in the file; an undo step), op=export (CSV, the card as PNG / SVG / PDF).
//
// A tool of its own rather than a section of read_building: read_building reads rooms and walls as solids and is Read
// Only; the schedule has state kept in the file that the AI sets (targets, the site), is the panel's table one for one,
// and is read again after every change ("FAR over by 0.30": take a floor off, read it again), so it answers short.

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::schedule {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);
// The answer's text from the window's table (JSON as core/arch/Schedule.h's toJson writes it).
QString text(const QJsonObject& table);

}  // namespace dnmcp::schedule
