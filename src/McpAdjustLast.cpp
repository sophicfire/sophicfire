// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71C: MCP's adjust_last (McpAdjustLast.h).
#include "McpAdjustLast.h"

#include <QJsonArray>
#include <QStringList>

namespace dnmcp::adjust {

const char* const kExampleArguments = "{\"options\": {\"Radius\": 2}}";
const char* const kExampleNote =
    "The FilletEdge just done run again with radius 2 on the same edges, still one undo step; the answer gives the new "
    "result's size and its check. adjust_last with no options lists the values the last step can change.";

namespace {

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString number(double v) { return QString::number(v, 'g', 6); }

QString valuesText(const QJsonArray& values)
{
    QStringList out;
    for (const auto& v : values) {
        const QJsonObject s = v.toObject();
        QString line = QStringLiteral("  %1 = %2 (%3").arg(s.value(QStringLiteral("key")).toString(), s.value(QStringLiteral("value")).toString(),
                                                           s.value(QStringLiteral("type")).toString());
        if (s.value(QStringLiteral("kind")).toString() == u"typed")
            line += QStringLiteral(", typed at \"%1\"").arg(s.value(QStringLiteral("label")).toString());
        if (s.contains(QStringLiteral("choices"))) {  // card 71F: one of these
            QStringList c;
            for (const auto& x : s.value(QStringLiteral("choices")).toArray()) c << x.toString();
            line += QStringLiteral(": %1").arg(c.join(QLatin1Char('|')));
        }
        out << line + QLatin1Char(')');
    }
    return out.join(QLatin1Char('\n'));
}

QString madeText(const QJsonArray& made)
{
    QStringList out;
    for (const auto& v : made) {
        const QJsonObject m = v.toObject();
        const QJsonArray s = m.value(QStringLiteral("size")).toArray();
        QString line = QStringLiteral("  object %1: size %2 x %3 x %4").arg(QString::number(m.value(QStringLiteral("id")).toInteger()),
                                                                           number(s.at(0).toDouble()), number(s.at(1).toDouble()),
                                                                           number(s.at(2).toDouble()));
        if (m.contains(QStringLiteral("volume"))) line += QStringLiteral(", volume %1").arg(number(m.value(QStringLiteral("volume")).toDouble()));
        line += QStringLiteral("; check: %1").arg(m.value(QStringLiteral("check")).toString());
        out << line;
    }
    return out.isEmpty() ? QStringLiteral("  (no object)") : out.join(QLatin1Char('\n'));
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "adjust_last"},
            {"description",
             QStringLiteral("Change the values of the step just done without redoing the chain (card 71C): the last command is undone and "
                            "run again with the same picked input (objects, edges, faces, points) and the new values, still as one undo "
                            "step (undo once: the model before that command). Without options: the values it can change (numbers "
                            "typed at its prompts and its options: counts, radii, distances, Yes/No) - Read Only. With options="
                            "{\"Radius\": 2, \"Solid\": \"No\"} (keys as listed): the answer gives the new result's size and its check. "
                            "Refused, with the reason, once anything else changed the model after that step, while a command runs, "
                            "and for commands that cannot run again with the same input (drags, their own windows). A command with "
                            "construction history changes through its history. Modifiers (62A) stay editable with the modifiers tool.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"options", QJsonObject{{"type", "object"},
                                                              {"description", QStringLiteral("The values to change, by key: {\"Radius\": 2}. Omit to list them.")}}}}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"adjust_last") return std::nullopt;
    if (a.contains(QStringLiteral("options")) && !a.value(QStringLiteral("options")).isObject())
        return textResult(QStringLiteral("adjust_last: options is an object, {\"Radius\": 2}."), true);
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("adjust_last");
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("adjust_last: ") + r.value(QStringLiteral("error")).toString(), true);
    const QString command = r.value(QStringLiteral("command")).toString();
    const QJsonObject options = a.value(QStringLiteral("options")).toObject();
    if (options.isEmpty()) {
        const QJsonArray values = r.value(QStringLiteral("values")).toArray();
        return textResult(QStringLiteral("Last step: %1. Values it can change (adjust_last options={\"Key\": value}):\n%2\nIts result now:\n%3")
                              .arg(command, values.isEmpty() ? QStringLiteral("  (none)") : valuesText(values),
                                   madeText(r.value(QStringLiteral("made")).toArray())));
    }
    QStringList changed;
    for (const auto& c : r.value(QStringLiteral("changed")).toArray()) changed << c.toString();
    QString head = changed.isEmpty() ? QStringLiteral("%1: nothing differs from the values it has; nothing done.").arg(command)
                                     : QStringLiteral("%1 run again with %2%3 (one undo step: undo once returns to the model before %1).")
                                           .arg(command, changed.join(QStringLiteral(", ")),
                                                r.value(QStringLiteral("via_history")).toBool() ? QStringLiteral(", through its history") : QString());
    return textResult(head + QStringLiteral("\nThe result:\n") + madeText(r.value(QStringLiteral("made")).toArray()));
}

}  // namespace dnmcp::adjust
