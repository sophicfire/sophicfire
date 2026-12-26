// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card SCULPT-AI-A (docs/commands/sculpt_ai.md): the MCP tool `sculpt`. op=stroke puts one brush stroke on an object at
// points given in model coordinates, its amount in model units, and answers what it did: how far the surface went along
// its normals (signed), the volume and box change, where, notes. It runs the command SculptStroke as run_command runs it
// (the user sees it, one undo step, Modeling permission), then asks the window for that run's report (cmd
// "sculpt_report") and gives it as JSON beside the command's words. dry=true runs it with Dry=Yes: nothing changes, the
// report is the same.
//
// Kept apart from McpBridge.cpp (a few hook lines there).

#include <functional>
#include <optional>
#include <vector>

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace dn {
struct SculptStrokeReport;
class Document;
}

namespace dnmcp::sculpt {

using CallTool = std::function<QJsonObject(const QString&, const QJsonObject&)>;
using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
struct Example {
    const char* tool;
    const char* arguments;
    const char* note;
};
const std::vector<Example>& examples();
// The SculptStroke line the arguments run, or an error (in `why`).
QString commandLine(const QJsonObject& args, QString& why);
// A stroke's report as JSON (the fields docs/commands/sculpt_ai.md section 2.2 names).
QJsonObject reportJson(const dn::SculptStrokeReport& r);
// The window's side: the last SculptStroke run ({"serial", "dry", "reports": [{"id", ...}]}).
QJsonObject windowAnswer();
// Card SCULPT-AI-B, the window's side: the last SculptEvaluate ({"serial", "report", "png" (base64) when `picture`}).
QJsonObject evaluationAnswer(bool picture);
// Card SCULPT-AI-C, the window's side: op=probe (curvature, sections, depth or normals of an object; a read).
QJsonObject probeAnswer(const dn::Document& doc, const QJsonObject& req);
// Card SCULPT-AI-F, the window's side: op=levels / op=layers (an object's subdivision levels and sculpt layers; a read).
QJsonObject levelsAnswer(const dn::Document& doc, const QJsonObject& req);
// Card SCULPT-AI-G: what is masked on the objects of id= (one or a list; else the selected ones): points, masked points,
// the masked share of the area, the masked part's box.
QJsonObject maskAnswer(const dn::Document& doc, const QJsonObject& req);
// The tool's answer (nothing for other tools).
std::optional<QJsonObject> call(const CallTool& callTool, const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::sculpt
