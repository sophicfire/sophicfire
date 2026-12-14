// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Adding DNURBS to an MCP client's settings file (docs/commands/mcp.md, Connect an AI Client) without disturbing what is
// already there (the user, 2026-11-19: other MCP servers must not be broken; mind where it goes and the braces).

#include <QJsonObject>
#include <QString>

#include <optional>

// The settings text with `name` set to `server` inside its "mcpServers" object, everything else exactly as it was, byte
// for byte: put after the last server there (a comma added after it), its value replaced if `name` is there already,
// or an "mcpServers" object added at the end of the outermost object when there is none; indented as the file is.
// An empty text gives a new file. Nothing, with `why`, when the text is not a JSON object, "mcpServers" is not an
// object, or the result would not read back as the old settings plus this one server.
std::optional<QString> mcpConfigWith(const QString& text, const QString& name, const QJsonObject& server, QString* why = nullptr);

// The control requests that only read (state, scene, object details, faces and edges ...): what an MCP client with Read
// Only permission may ask (docs/commands/mcp.md, mcp_knowledge.md). A camera read or a named view listed is read only
// too; MainWindow::mcpGate checks those apart, as they depend on the request's other fields.
bool mcpReadOnlyRequest(const QString& cmd);
