// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 63A (docs/commands/batch63_pattern_cloth.md, "63A 版片和缝线"): MCP's `cloth` tool, on the bridge's side. Pattern
// pieces (closed planar curves on the 版片 layer), their segments and the seams between them, all by name; the window
// does the work (cmd "cloth", MainWindowCloth.cpp). Card 63A: list, add_panel, segment, seam, pin, arrange, set; card 63B:
// sim and status; card 63C: bake, stretch and patterns_out.

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::cloth {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::cloth
