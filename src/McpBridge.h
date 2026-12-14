// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// `DNURBS --mcp` (docs/commands/mcp.md): an MCP server on standard input and output, with no window, that passes each
// tool call to the DNURBS window the user has open, through the control channel's socket file
// (docs/commands/control_channel.md). Written from the public MCP description (JSON-RPC 2.0, one message a line).

#include <QJsonObject>
#include <QString>

#include <functional>

// Card 37F (docs/commands/batch37_plan.md): DNURBS's MCP tools answered inside the window's own process, for run_code's
// dn.intent, dn.nodes ...: the bridge's own code for each tool, its requests to the window given to `ask` instead of
// the socket (as a plan's calls; intents join the run's one undo step).
std::function<QJsonObject(const QString& tool, const QJsonObject& args)> mcpToolsInProcess(std::function<QJsonObject(const QJsonObject&)> ask);

// Runs until standard input closes. `socketPath` empty: $DNURBS_CONTROL_SOCKET, else the usual control.sock.
int runMcpBridge(int argc, char** argv, const char* socketPath);
