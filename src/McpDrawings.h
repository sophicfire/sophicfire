// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 57E (docs/commands/batch57_plan.md, "57E MCP"): MCP's `drawings` tool, on the bridge's side. Architectural line
// drawings (card 57A: plans, sections, elevations with their annotation, 57B), sheets (57C) and their export (57D: a
// multi-page PDF, SVG files, pictures), through the window's cmd "drawings" (MainWindowDrawings.cpp):
//   op=list, create, change, delete (drawings and sheets kept in the file; an undo step each),
//   op=draw (one drawing or sheet now: its numbers, optionally as a picture), op=export (sheets to a file),
//   op=make_set (the usual set at once: a plan per floor, two sections, two elevations, an axon diagram, laid on sheets,
//   optionally exported).
// Its own tool rather than more ops of `diagram`: 51D diagram views are presentation graphics in a diagram style; these
// are drawings to scale, in pens, on numbered sheets with title blocks. The AI reads them back as numbers after each
// model change, and sees a sheet as a picture when it asks.

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::drawings {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::drawings
