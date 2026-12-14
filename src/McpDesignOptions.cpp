// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51C: MCP's design_options (McpDesignOptions.h).
#include "McpDesignOptions.h"

#include <QJsonArray>

namespace dnmcp::options {

const char* const kInstructions =
    "\n\nDesign options (card 51C): to try several schemes of one part (a tower's mass, a roof), keep them in one file as the "
    "options of an option group with design_options: op=create group=\"Tower\" options=[\"A\",\"B\",\"C\"], then op=work_in "
    "group=Tower option=A (its layer is current: what you model next goes into it; it is the primary one, shown) and model "
    "scheme A; op=work_in option=B and model B; and so on. Or op=add ids=[...] puts objects already made into an option. "
    "Objects in no group are shared by every scheme (the site, the context, a podium): do not put them in. Only the primary "
    "option is shown and counted (schedule, floor areas, diagrams); op=switch makes another primary. op=table compares them "
    "(the schedule's numbers for each scheme, volumes, heights, the change from the primary), op=image the picture (one tile "
    "an option, a building drawn by its masses; kind=side_by_side draws them as the active viewport shows them). op=accept keeps one option as ordinary "
    "objects and deletes the others (one undo step): only when the user chose.";

const char* const kExampleArguments = "{\"op\": \"create\", \"group\": \"Tower\", \"options\": [\"A\", \"B\", \"C\"]}";
const char* const kExampleNote =
    "An option group Tower with options A, B and C (sublayers of Design Options); then op=work_in option=A and model the "
    "first scheme, op=work_in option=B the second ..., op=table and op=image compare them.";

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString groupsText(const QJsonArray& groups)
{
    if (groups.isEmpty()) return QStringLiteral("No design options in the model.");
    QStringList out;
    for (const auto& gv : groups) {
        const QJsonObject g = gv.toObject();
        QStringList opts;
        for (const auto& ov : g.value(QStringLiteral("options")).toArray()) {
            const QJsonObject o = ov.toObject();
            QStringList ids;
            for (const auto& i : o.value(QStringLiteral("objects")).toArray()) ids << QString::number(qint64(i.toDouble()));
            opts << QStringLiteral("  %1%2: %3 objects [%4]%5")
                        .arg(o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("primary")).toBool() ? QStringLiteral(" (primary, shown)") : QStringLiteral(" (hidden)"))
                        .arg(ids.size())
                        .arg(ids.join(QStringLiteral(", ")),
                             o.contains(QStringLiteral("note")) ? QStringLiteral(" - ") + o.value(QStringLiteral("note")).toString() : QString());
        }
        out << QStringLiteral("%1 (layer %2):").arg(g.value(QStringLiteral("group")).toString(), g.value(QStringLiteral("layer")).toString()) << opts;
    }
    return out.join(QLatin1Char('\n'));
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "design_options"},
            {"description",
             QStringLiteral("Design options: several schemes of a part kept in one file. op=list (default) the option groups, their options and "
                            "objects; op=create group= options=[...]; op=add group= option= ids=[...] (made when missing; primary=false keeps "
                            "the primary as it is); op=take_out ids=[...] (shared again, back on their own layers); op=switch group= option= "
                            "(primary: shown and counted; the others hidden, kept); op=work_in group= option= (primary and its layer current: "
                            "model into it); op=new_option group= [option=]; op=rename group= option= to=; op=table group= (one column an "
                            "option: floor area, low headroom, floors, footprint, FAR from the schedule of that scheme alone (its floors cut up to "
                            "its own levels: options on one plot do not cut each other's storeys); volume, height, objects; export= "
                            "a .csv path); op=image group= kind=diagram|side_by_side [style= view=axon|plan|viewport export=.png/.svg/.pdf]; "
                            "op=accept group= option= keeps that option as ordinary objects and deletes the other options' objects (one undo "
                            "step); op=delete_option group= option=. list, table and image (without export) are Read Only; the others need "
                            "Modeling.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"},
                                                         {"enum", QJsonArray{"list", "create", "add", "take_out", "switch", "work_in", "new_option", "rename",
                                                                             "table", "image", "accept", "delete_option"}},
                                                         {"description", "What to do (default list)."}}},
                                      {"group", prop("string", QStringLiteral("The option group's name (\"Tower mass\")."))},
                                      {"option", prop("string", QStringLiteral("The option's name (\"A\", \"Slim\")."))},
                                      {"options", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}, {"description", "create: the options' names (default A, B)."}}},
                                      {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", "add, take_out: the objects."}}},
                                      {"primary", prop("boolean", QStringLiteral("add: make the option primary (default true)."))},
                                      {"to", prop("string", QStringLiteral("rename: the new name."))},
                                      {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"diagram", "side_by_side"}}, {"description", "image: the comparison sheet (default) or the viewport's tiles."}}},
                                      {"style", prop("string", QStringLiteral("image kind=diagram: a diagram style's id (default the grammar's)."))},
                                      {"view", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"axon", "plan", "viewport"}}, {"description", "image kind=diagram: the view."}}},
                                      {"tile_width", prop("integer", QStringLiteral("image kind=side_by_side: pixels a tile (default 360)."))},
                                      {"export", prop("string", QStringLiteral("table: a .csv path; image: a .png (.svg, .pdf for the diagram) path. Whole paths."))},
                                      {"image", prop("boolean", QStringLiteral("image: give the picture back (default true)."))}}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"design_options") return std::nullopt;
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("options");
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("design_options: ") + r.value(QStringLiteral("error")).toString(), true);
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    if (op == u"table") {
        QString t = r.value(QStringLiteral("text")).toString().trimmed();
        if (r.contains(QStringLiteral("exported"))) t += QStringLiteral("\nwritten to ") + r.value(QStringLiteral("exported")).toString();
        t += QStringLiteral("\n(* the primary option; in brackets the change from it. Floor numbers are the schedule's for the scheme with that option primary.)");
        return textResult(t);
    }
    if (op == u"image") {
        QStringList out;
        out << QStringLiteral("%1 picture of %2").arg(r.value(QStringLiteral("kind")).toString(), a.value(QStringLiteral("group")).toString());
        for (const auto& tv : r.value(QStringLiteral("tiles")).toArray())
            out << QStringLiteral("  %1 — %2").arg(tv.toObject().value(QStringLiteral("title")).toString(), tv.toObject().value(QStringLiteral("caption")).toString());
        if (r.contains(QStringLiteral("exported"))) out << QStringLiteral("written to ") + r.value(QStringLiteral("exported")).toString();
        out << r.value(QStringLiteral("text")).toString().trimmed();
        QJsonArray content{QJsonObject{{"type", "text"}, {"text", out.join(QLatin1Char('\n'))}}};
        if (r.contains(QStringLiteral("png"))) content.append(QJsonObject{{"type", "image"}, {"data", r.value(QStringLiteral("png")).toString()}, {"mimeType", "image/png"}});
        return QJsonObject{{"content", content}};
    }
    QString t;
    if (r.contains(QStringLiteral("moved"))) t += QStringLiteral("%1 objects moved into the option.\n").arg(r.value(QStringLiteral("moved")).toInt());
    if (r.contains(QStringLiteral("taken_out"))) t += QStringLiteral("%1 objects taken out (shared again).\n").arg(r.value(QStringLiteral("taken_out")).toInt());
    if (r.contains(QStringLiteral("kept")))
        t += QStringLiteral("%1 objects kept as ordinary objects, %2 deleted (undo takes it back).\n").arg(r.value(QStringLiteral("kept")).toInt()).arg(r.value(QStringLiteral("deleted")).toInt());
    if (r.contains(QStringLiteral("option"))) t += QStringLiteral("option %1 made.\n").arg(r.value(QStringLiteral("option")).toString());
    t += groupsText(r.value(QStringLiteral("groups")).toArray());
    return textResult(t);
}

}  // namespace dnmcp::options
