// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61A: intent op=form_style (McpIntentForm.h). The window does the work (MainWindowStyles.cpp, request form_style).
#include "McpIntentForm.h"

#include <QJsonDocument>

namespace dnmcp::formstyle {

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

const QStringList& args()
{
    static const QStringList a = {QStringLiteral("id"),     QStringLiteral("style"), QStringLiteral("mix"),
                                  QStringLiteral("params"), QStringLiteral("steps"), QStringLiteral("keep_shape")};
    return a;
}

}  // namespace

const char* const kInstructions =
    "\n\nForm languages (card 61A): a form language is a way of treating any shape (hard surface, organic hard surface, "
    "abstract sculpture), written as data: describe_style kind=form lists them, find_styles kind=form finds one by words, "
    "describe_style kind=form name=schema gives the format to write one. intent op=form_style id=SOLID style=NAME (or a "
    "language written as JSON) runs its operations in order with the existing commands (fillets in tiers, split lines, "
    "recessed panels, holes through ...), each its own undo step; steps=N stops after N to see the process; params="
    "{\"2\": {\"size\": 0.2}} changes a step (on a result: made again from its hidden shape). The answer lists each step "
    "(done, skipped, a gap with what is missing, failed and why) and check style_fit's criteria; check ids=[R] "
    "checks=[\"style_fit\"] style=NAME measures them again.";

QStringList opNames() { return {QStringLiteral("form_style")}; }

QJsonObject intentProperties()
{
    return QJsonObject{
        {"style", QJsonObject{{"description", QStringLiteral("form_style: the form language, a name (restrained-industrial, pierced-mass ...; "
                                                             "describe_style kind=form lists them) or one written as JSON (text or an object).")}}},
        {"mix", prop("string", QStringLiteral("form_style: other languages mixed in by weight (\"pierced-mass 0.3\") or a layer taken whole (\"; sequence=pierced-mass\")."))},
        {"params", QJsonObject{{"type", "object"},
                               {"description", QStringLiteral("form_style: steps changed by number (from 1) or name: {\"2\": {\"size\": 0.2}, \"split line\": {\"count\": 2}}. "
                                                              "Sizes are shares of the shape's smallest dimension.")}}},
        {"steps", prop("integer", QStringLiteral("form_style: run only the first N operations (left out: all)."))},
        {"keep_shape", prop("boolean", QStringLiteral("form_style: keep the shape shown (left out: hidden; the result is a new object)."))},
    };
}

QJsonArray opsDescribed()
{
    const QJsonObject example{{"op", "form_style"}, {"id", 1}, {"style", "restrained-industrial"}};
    return {QJsonObject{{"op", "form_style"},
                        {"arguments", QJsonArray::fromStringList(args())},
                        {"what", QStringLiteral("Makes the solid again in a form language: its operations one by one with the existing commands, each "
                                                "its own undo step; answers each step (done, skipped, a gap with what is missing, failed) and the "
                                                "language's recognition criteria measured on the result (check style_fit).")},
                        {"example", QJsonObject{{"arguments", example},
                                                {"what_it_does", QStringLiteral("Solid 1 in the restrained industrial language: tiered fillets, one split "
                                                                                "line, a recessed panel; the box hidden, the result a new object.")}}}}};
}

QString argumentsError(const QJsonObject& a)
{
    if (a.value(QStringLiteral("op")).toString() != u"form_style") return QStringLiteral("error: intent has no op '%1'. Nothing was done.").arg(a.value(QStringLiteral("op")).toString());
    QStringList unknown;
    for (auto it = a.begin(); it != a.end(); ++it)
        if (it.key() != u"op" && it.key() != u"dry_run" && !args().contains(it.key())) unknown << it.key();
    if (!unknown.isEmpty())
        return QStringLiteral("error: intent op=form_style does not know %1 (its arguments: %2, dry_run). Nothing was done.")
            .arg(unknown.join(QStringLiteral(", ")), args().join(QStringLiteral(", ")));
    if (!a.value(QStringLiteral("id")).isDouble()) return QStringLiteral("error: intent op=form_style needs id= (the solid; get_scene lists them). Nothing was done.");
    if (a.contains(QStringLiteral("params")) && !a.value(QStringLiteral("params")).isObject())
        return QStringLiteral("error: params is a group {\"2\": {\"size\": 0.2}}. Nothing was done.");
    return {};
}

QJsonObject call(const IntentHost& host, const QJsonObject& a)
{
    if (const QString why = argumentsError(a); !why.isEmpty()) return textResult(why, true);
    QJsonObject req = a;
    req.remove(QStringLiteral("op"));
    req["cmd"] = QStringLiteral("form_style");
    const QJsonObject r = host.ask(req);
    if (!r.value(QStringLiteral("ok")).toBool())
        return textResult(QStringLiteral("error: intent form_style: %1 Nothing was done.").arg(r.value(QStringLiteral("error")).toString(QStringLiteral("no answer"))), true);
    return textResult(r.value(QStringLiteral("text")).toString());
}

}  // namespace dnmcp::formstyle
