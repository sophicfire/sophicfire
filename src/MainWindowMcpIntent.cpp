// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 33A (docs/commands/ai_native_intents.md): MCP's intent tool, the window's side. The bridge asks here what an
// intent comes to on the model as it is now; the expansion is core/Intents (read only: nothing is changed here). The
// bridge then runs the calls one by one through the channel, as plan runs its calls (one undo step, all taken back when
// one fails, a preview on a copy with dry_run).
//   intent {args, stage, made, carry}  ->  {ok, steps: [{tool, args}], summary, more, notes, carry}
//        args: the intent tool's arguments (op and its own); stage from 0; made: each call run so far's new object ids;
//        carry: what the last stage handed on. Refused: {ok: false, error}.
// Points in the calls are typed in the active viewport's construction plane (where run_command's points go).
// The answers are English, for the AI client (as the channel's other answers).
#include "MainWindow.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "ViewportWidget.h"
#include "core/Intents.h"

namespace {

dn::json::Value toCore(const QJsonValue& v)
{
    if (!v.isObject()) return {};
    auto parsed = dn::json::parse(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact).toStdString());
    return parsed ? *parsed : dn::json::Value();
}

QJsonValue fromCore(const dn::json::Value& v)
{
    if (v.isNull()) return QJsonValue();
    return QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(v))).object();
}

}  // namespace

QJsonObject MainWindow::mcpIntentRequest(const QJsonObject& req)
{
    const dn::json::Value args = toCore(req.value(QStringLiteral("args")));
    std::vector<std::vector<long long>> made;
    for (const auto& call : req.value(QStringLiteral("made")).toArray()) {
        made.emplace_back();
        for (const auto& id : call.toArray()) made.back().push_back(id.toInteger());
    }
    const ON_Plane cplane = activeViewport() ? activeViewport()->cplane() : ON_Plane::World_xy;
    const dn::IntentExpansion e =
        dn::expandIntent(m_doc, args, cplane, req.value(QStringLiteral("stage")).toInt(), made, toCore(req.value(QStringLiteral("carry"))));
    if (!e.why.empty()) return {{"ok", false}, {"error", QString::fromStdString(e.why)}};
    QJsonArray steps, notes;
    for (const dn::IntentStep& s : e.steps)
        steps.append(QJsonObject{{"tool", QString::fromStdString(s.tool)}, {"args", fromCore(s.args)}});
    for (const std::string& n : e.notes) notes.append(QString::fromStdString(n));
    QJsonObject o{{"ok", true}, {"steps", steps}, {"summary", QString::fromStdString(e.summary)}, {"more", e.more}, {"notes", notes}};
    if (!e.carry.isNull()) o["carry"] = fromCore(e.carry);
    return o;
}
