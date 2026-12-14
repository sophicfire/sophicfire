// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 37F (docs/commands/batch37_plan.md): the MCP side of run_code (JavaScript run in DNURBS against the model, one
// undo step, Modeling permission) and describe_script_api (its library, one function or a search, with examples).
// The bridge (McpBridge.cpp) lists these tools, says the paragraph below when a client connects, and passes their
// calls here; run_code itself runs in the window (cmd "code", MainWindowMcpCode.cpp).

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::code {

// The two tools' definitions.
QJsonArray tools();
// Said to the client when it connects.
extern const char* const kInstructions;
// A call of run_code or describe_script_api (nothing for another tool); `ask` sends a request to the window.
std::optional<QJsonObject> call(const QString& name, const QJsonObject& args, const std::function<QJsonObject(const QJsonObject&)>& ask);

}  // namespace dnmcp::code
