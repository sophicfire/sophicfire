// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card NODEAI (docs/commands/nodes_for_ai.md): the `nodes` tool as tools/list gives it, slim, and one op described on
// demand. The full tool (every op in one long description, about 80 arguments) was sent to every client on every
// connection, and most of it is for ops a client rarely uses (wedge, ui, physics, pickpoints ...). tools/list now gives
// the common ops, the arguments they take and where to read the rest; the full definition stays what the bridge checks
// arguments against (old calls still work) and what describe_tool nodes gives; describe_tool name=nodes op=NAME gives
// one op: what it does, its arguments with their descriptions, an example.

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <optional>

namespace dnmcp::nodesops {

// The slim `nodes` tool made from the full one (its annotations kept; the arguments the slim one lists keep their full
// schema, with shorter descriptions where the full ones run long).
QJsonObject slimNodesTool(const QJsonObject& full);
// `tools` with the `nodes` tool made slim (the others as they are).
QJsonArray withSlimNodesTool(QJsonArray tools);
// describe_tool name=nodes op=NAME: the op's line, its arguments (each with the full tool's description) and an example.
// Nothing (and `why`, with the nearest ops) when there is no such op.
std::optional<QJsonObject> describeNodesOp(const QJsonObject& full, const QString& op, QString* why);
// Every op that has a line (for tests and the docs).
QStringList describedNodesOps();

}  // namespace dnmcp::nodesops
