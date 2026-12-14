// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67E: intent op=vehicle (McpIntentVehicle.h).
#include "McpIntentVehicle.h"

#include <QJsonDocument>
#include <QRegularExpression>

#include "core/VehicleIntent.h"

namespace dnmcp::vehicle {

namespace {

namespace vi = dn::vehicle::intent;

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

const QStringList& args()
{
    static const QStringList a = {QStringLiteral("say"), QStringLiteral("type"), QStringLiteral("language"), QStringLiteral("values"), QStringLiteral("person")};
    return a;
}

QString textOf(const QJsonObject& r)
{
    QStringList t;
    for (const auto& v : r.value(QStringLiteral("content")).toArray()) t << v.toObject().value(QStringLiteral("text")).toString();
    return t.join(QLatin1Char('\n'));
}

double metresPerUnit(const QString& units)
{
    if (units == u"millimeters") return 0.001;
    if (units == u"centimeters") return 0.01;
    if (units == u"inches") return 0.0254;
    if (units == u"feet") return 0.3048;
    if (units == u"kilometers") return 1000;
    return 1;
}

}  // namespace

const char* const kInstructions =
    "\n\nA vehicle in one sentence (card 67E): intent op=vehicle say=\"a wedge two-door sports car, wheelbase 2.5 m\" (or "
    "\"一辆楔形的两门跑车，轴距 2.5 米\") reads the category (24: sedan, hatchback, fastback, SUV, sports car, pickup, van, "
    "convertible, bicycle, motorcycle, truck, bus, tram, locomotive, airliner, business jet, light aircraft, glider, "
    "helicopter, drone, sailboat, speedboat, yacht, cargo ship), the form language (16 by period and region: streamline, "
    "tailfin, wedge, biodesign, hard-edge, electric minimalism, Italian coachbuilding, German functionalism, Japanese, "
    "American muscle; three aircraft and three boat periods; describe_style kind=vehicle lists them) and values said with a "
    "number (wheelbase, length, width, height, track, wheel diameter or rim inches, ground clearance, overhangs, span, beam, "
    "freeboard, a person's stature), builds it with Vehicle (the package, the 67B body surface, the 67C parts, the language's "
    "moves) and runs check vehicle_package, vehicle_surface and style_fit on it, all one undo step. type=, language=, "
    "values={\"wheelbase\": 2.5} (metres) win over the sentence. get_guide topic=vehicles gives the method, including "
    "reading a side view back into a package (reference_image op=vehicle).";

QStringList opNames() { return {QStringLiteral("vehicle")}; }

QJsonObject intentProperties()
{
    return QJsonObject{
        {"type", prop("string", QStringLiteral("vehicle: the category by id or name (sedan, sports-car, suv, airliner, sailboat ...; Vehicle List); wins over the sentence."))},
        {"language", prop("string", QStringLiteral("vehicle: the form language by id or name (wedge, streamline, japanese, composite-era ...; describe_style kind=vehicle); wins over the sentence."))},
        {"values", QJsonObject{{"type", "object"},
                               {"description", QStringLiteral("vehicle: package values in metres (degrees for angles) by field: {\"wheelbase\": 2.5, \"wheel_d\": 0.7, "
                                                              "\"roof\": 1.2}; win over the sentence (Vehicle Describe=schema names the fields).")}}},
        {"person", prop("number", QStringLiteral("vehicle: the person's stature in metres (default 1.75)."))},
    };
}

QJsonArray opsDescribed()
{
    const QJsonObject example{{"op", "vehicle"}, {"say", "a wedge two-door sports car, wheelbase 2.5 m"}};
    return {QJsonObject{{"op", "vehicle"},
                        {"arguments", QJsonArray::fromStringList(args())},
                        {"what", QStringLiteral("One sentence makes one vehicle: reads the category, the form language and values said with numbers "
                                                "(Chinese or English), builds it with Vehicle (package, body surface, parts, the language's moves), runs "
                                                "check vehicle_package, vehicle_surface and style_fit on it, and answers what was built, heard and assumed; "
                                                "one undo step.")},
                        {"example", QJsonObject{{"arguments", example},
                                                {"what_it_does", QStringLiteral("A sports car with a 2.5 m wheelbase (its overhangs and cabin follow the category's "
                                                                                "rules) shaped by the wedge language: a low nose, the line rising to a high cut tail, "
                                                                                "a flat windscreen; checked for its package, its reflections and both sets of criteria.")}}}}};
}

QString argumentsError(const QJsonObject& a)
{
    if (a.value(QStringLiteral("op")).toString() != u"vehicle") return QStringLiteral("error: intent has no op '%1'. Nothing was done.").arg(a.value(QStringLiteral("op")).toString());
    QStringList unknown;
    for (auto it = a.begin(); it != a.end(); ++it)
        if (it.key() != u"op" && it.key() != u"dry_run" && !args().contains(it.key())) unknown << it.key();
    if (!unknown.isEmpty())
        return QStringLiteral("error: intent op=vehicle does not know %1 (its arguments: %2, dry_run). Nothing was done.")
            .arg(unknown.join(QStringLiteral(", ")), args().join(QStringLiteral(", ")));
    if (a.value(QStringLiteral("say")).toString().trimmed().isEmpty() && a.value(QStringLiteral("type")).toString().isEmpty() &&
        a.value(QStringLiteral("language")).toString().isEmpty())
        return QStringLiteral("error: intent op=vehicle needs say=\"<the vehicle in one sentence>\" (or type= / language=). Nothing was done.");
    if (a.contains(QStringLiteral("values")) && !a.value(QStringLiteral("values")).isObject())
        return QStringLiteral("error: intent op=vehicle values= is an object of numbers in metres ({\"wheelbase\": 2.5}). Nothing was done.");
    return {};
}

QJsonObject call(const IntentHost& host, const QJsonObject& a)
{
    if (const QString why = argumentsError(a); !why.isEmpty()) return textResult(why, true);
    vi::Given given;
    given.type = a.value(QStringLiteral("type")).toString().toStdString();
    given.language = a.value(QStringLiteral("language")).toString().toStdString();
    given.person = a.value(QStringLiteral("person")).toDouble(0);
    const QJsonObject values = a.value(QStringLiteral("values")).toObject();
    for (auto it = values.begin(); it != values.end(); ++it)
        if (it.value().isDouble()) given.values[it.key().toStdString()] = it.value().toDouble();
    const vi::Parsed p = vi::parse(a.value(QStringLiteral("say")).toString().toStdString(), given);
    if (!p.ok()) return textResult(QStringLiteral("error: intent vehicle: %1. Nothing was done.").arg(QString::fromStdString(p.why)), true);
    const double mpu = metresPerUnit(host.ask({{"cmd", "state"}}).value(QStringLiteral("units")).toString());
    const QString line = QString::fromStdString(p.command(1.0 / mpu));
    const bool dry = a.value(QStringLiteral("dry_run")).toBool(false);
    const QJsonObject begun = host.ask({{"cmd", "plan"}, {"action", "begin"}, {"mode", dry ? "dry_run" : "run"}, {"steps", 0},
                                        {"summary", QString()}, {"label", QStringLiteral("intent vehicle")}});
    if (!begun.value(QStringLiteral("ok")).toBool()) return textResult(begun.value(QStringLiteral("error")).toString(QStringLiteral("refused")), true);
    const QJsonObject r = host.call(QStringLiteral("run_command"), {{"command", line}});
    const QString built = textOf(r);
    QJsonArray ids;
    static const QRegularExpression newRe(QStringLiteral("^new: id (\\d+)"));
    for (const QString& l : built.split(QLatin1Char('\n')))
        if (auto m = newRe.match(l); m.hasMatch()) ids.append(m.captured(1).toLongLong());
    QString error;
    if (r.value(QStringLiteral("isError")).toBool() || built.startsWith(QStringLiteral("error:"))) error = built.section(QLatin1Char('\n'), 0, 0);
    else if (ids.isEmpty()) error = QStringLiteral("Vehicle made nothing (%1)").arg(built.section(QLatin1Char('\n'), 0, 1));
    QStringList checks;
    if (error.isEmpty()) {
        auto summarise = [&](const QJsonObject& c, const QString& what) {
            if (!c.value(QStringLiteral("ok")).toBool()) {
                checks << QStringLiteral("%1: %2").arg(what, c.value(QStringLiteral("error")).toString(QStringLiteral("no answer")));
                return;
            }
            int listed = 0;
            for (const auto& v : c.value(QStringLiteral("results")).toArray()) {
                const QJsonObject row = v.toObject();
                const QString item = row.value(QStringLiteral("item")).toString(), check = row.value(QStringLiteral("check")).toString();
                if (check == u"style_fit" || item == u"package" || item == u"surface") {
                    checks << QStringLiteral("%1: %2").arg(check == u"style_fit" ? QStringLiteral("style_fit %1").arg(row.value(QStringLiteral("style")).toString()) : check,
                                                          row.value(QStringLiteral("summary")).toString());
                    continue;
                }
                if (row.value(QStringLiteral("level")).toString() == u"fail" && listed++ < 6)
                    checks << QStringLiteral("  [fail] %1 %2: %3").arg(check, item, row.value(QStringLiteral("summary")).toString());
            }
        };
        summarise(host.ask({{"cmd", "check"}, {"ids", ids}, {"checks", QJsonArray{"vehicle_package", "vehicle_surface"}}}), QStringLiteral("check"));
        summarise(host.ask({{"cmd", "check"}, {"ids", ids}, {"checks", QJsonArray{"style_fit"}}, {"kind", "vehicle"}, {"style", QString::fromStdString(p.params.category)}}),
                  QStringLiteral("style_fit"));
        if (!p.params.language.empty())
            summarise(host.ask({{"cmd", "check"}, {"ids", ids}, {"checks", QJsonArray{"style_fit"}}, {"kind", "vehicle"}, {"style", QString::fromStdString(p.params.language)}}),
                      QStringLiteral("style_fit"));
    }
    const bool keep = error.isEmpty() && !dry;
    const QJsonObject ended = host.ask({{"cmd", "plan"}, {"action", "end"}, {"keep", keep}, {"steps", 1}, {"summary", QStringLiteral("Vehicle")},
                                        {"note", error.isEmpty() ? QString() : QStringLiteral("intent vehicle failed: %1").arg(error)}});
    QStringList out;
    if (!error.isEmpty()) {
        out << QStringLiteral("error: intent vehicle failed: %1").arg(error)
            << (dry ? QStringLiteral("(dry run) The model is as it was.") : QStringLiteral("Taken back: the model is as it was before the intent (nothing to undo)."));
    } else if (dry) {
        out << QStringLiteral("dry run: intent vehicle made it on a copy; the model, the window and the undo history are as they were.");
    } else {
        out << QStringLiteral("intent vehicle done as one undo step (%1); undo once takes it all back.")
                   .arg(ended.value(QStringLiteral("undo")).toString(QStringLiteral("[AI] intent vehicle")));
    }
    out << QString::fromStdString(p.summary());
    QStringList heard;
    for (const auto& h : p.heard) heard << QString::fromStdString(h);
    if (!heard.isEmpty()) out << QStringLiteral("heard: ") + heard.join(QStringLiteral("; "));
    if (error.isEmpty()) {
        out << checks;
        QStringList idText;
        for (const auto& v : ids) idText << QString::number(v.toInteger());
        out << QStringLiteral("objects: %1 new (ids %2)").arg(ids.size()).arg(idText.size() > 8 ? idText.first() + QStringLiteral(" .. ") + idText.last() : idText.join(QStringLiteral(", ")));
    }
    out << QStringLiteral("command (the same line by hand): run_command \"%1\"").arg(line);
    out << QStringLiteral("then: screenshot from=\"Right\" (the side) and from=\"SW\"; select the package and Vehicle Edit Wheelbase= (or set_history_value wheelbase=) to change it; "
                          "VehicleStyle Language= for another language.");
    return textResult(out.join(QLatin1Char('\n')), !error.isEmpty());
}

}  // namespace dnmcp::vehicle
