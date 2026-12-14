// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35B (docs/commands/arch_objects_semantics.md): the window's side of MCP's architecture intents (control channel cmd
// "arch": {op, args}): the op done on the model in one undo step (core/arch/ArchIntent.h), inside the plan the bridge
// (src/McpIntentArch.cpp) opened, so a failure or a dry run is taken back by the plan.
#include "MainWindow.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "core/arch/ArchIntent.h"

QJsonObject MainWindow::mcpArchRequest(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString();
    const QByteArray text = QJsonDocument(req.value(QStringLiteral("args")).toObject()).toJson(QJsonDocument::Compact);
    std::string why;
    const auto args = dn::json::parse(text.toStdString(), &why);
    if (!args) return {{"ok", false}, {"error", QString::fromStdString(why)}};  // i18n: as is (for the AI client)
    m_doc.beginUndo(("[AI] intent " + op).toStdString());
    const dn::arch::intent::Answer a = dn::arch::intent::run(m_doc, op.toStdString(), *args);
    m_doc.endUndo();
    if (!a.ok()) return {{"ok", false}, {"error", QString::fromStdString(a.error)}};
    auto list = [](const std::vector<std::string>& v) {
        QJsonArray out;
        for (const auto& s : v) out.append(QString::fromStdString(s));
        return out;
    };
    QJsonArray made;
    for (dn::ObjectId id : a.made) made.append(qint64(id));
    return {{"ok", true}, {"result", list(a.lines)}, {"changes", list(a.changes)}, {"notes", list(a.notes)}, {"made", made}};
}
