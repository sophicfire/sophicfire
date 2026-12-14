// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51B: MCP's schedule tool (McpSchedule.h).
#include "McpSchedule.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

#include <cmath>

namespace dnmcp::schedule {

namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}
QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

QString area(double m2)
{
    QString s = QString::number(std::llround(m2));
    for (int i = int(s.size()) - 3; i > (s.startsWith(u'-') ? 1 : 0); i -= 3) s.insert(i, u',');
    return s;
}

}  // namespace

const char* const kExampleArguments = "{\"op\": \"set\", \"targets\": {\"far\": {\"max\": 2.5}, \"floor\": {\"max\": 2000}, \"uses\": {\"residential\": [60, 70]}}}";
const char* const kExampleNote =
    "FAR at most 2.5, no floor over 2000 m2, housing 60-70 % of the GFA: kept in the file (one undo step); the answer is the "
    "schedule with each target passing or missed and by how much. {\"op\": \"set\", \"site\": 12} picks curve 12 as the site; "
    "{} reads the schedule; {\"op\": \"export\", \"path\": \"/tmp/schedule.csv\"} writes it (.png / .svg: the card); "
    "{\"op\": \"export\", \"card\": \"structure\", \"path\": \"/tmp/structure.png\"} writes the structure cards (card 52D).";

const char* const kInstructions =
    "\n\nArea schedule (card 51B): schedule reads the live area table the user sees in the Schedule panel: GFA (floors cut from "
    "masses by FloorsFromMass, 35A rooms, or flat plates with a programme role), each floor's area and its low-headroom part, "
    "the site's area, FAR, coverage and each use's share, and the targets kept in the file with by how much each is missed "
    "(\"FAR 2.80 over 2.50 by 0.30\"). Set targets and the site with op=set; after changing the masses or storeys read it "
    "again and fix what is over (take a floor off, set back the top, change a use).";

QJsonObject tool()
{
    QJsonObject bound{{"description", QStringLiteral("A target: a number (the most), [min, max] (null for an open end), or {\"min\": .., \"max\": ..}; "
                                                     "null removes it.")},
                      {"anyOf", QJsonArray{QJsonObject{{"type", "number"}}, QJsonObject{{"type", "array"}}, QJsonObject{{"type", "object"}},
                                           QJsonObject{{"type", "null"}}}}};
    QJsonObject far = bound, cov = bound, gfa = bound, floor = bound;
    far["description"] = QStringLiteral("FAR (GFA over the site's area). ") + bound.value(QStringLiteral("description")).toString();
    cov["description"] = QStringLiteral("Coverage in percent (the plan's footprint over the site). ") + bound.value(QStringLiteral("description")).toString();
    gfa["description"] = QStringLiteral("GFA in m2. ") + bound.value(QStringLiteral("description")).toString();
    floor["description"] = QStringLiteral("Every floor's area in m2 (2000: no floor over 2000 m2). ") + bound.value(QStringLiteral("description")).toString();
    QJsonObject targets{
        {"type", "object"},
        {"description", QStringLiteral("op=set: targets to set (merged with those kept; null removes one). replace=true: these only.")},
        {"properties", QJsonObject{{"far", far},
                                   {"coverage", cov},
                                   {"gfa", gfa},
                                   {"floor", floor},
                                   {"uses", QJsonObject{{"type", "object"},
                                                        {"description", QStringLiteral("A use's share of the GFA in percent: {\"residential\": [60, 70], "
                                                                                       "\"retail\": {\"max\": 15}}. Uses are 35A rooms' use and plates' "
                                                                                       "programme (res, off, com, pub, edu, trn, her; residential, office, "
                                                                                       "retail ... are read so).")}}}}}};
    return {{"name", "schedule"},
            {"description",
             QStringLiteral(
                 "The live area schedule (card 51B), the same table as the Schedule panel: GFA in m2, the floors bottom first (each "
                 "floor's counted area and low-headroom area apart, from floors cut from masses by FloorsFromMass, 35A rooms, or "
                 "flat plates with a Diagram.Role programme), the footprint, the site's area (picked, or the one lot / object named "
                 "Site), FAR, coverage, each use's share, and the targets kept in the file, each passing or missed with by how much. "
                 "op=read (default; Read Only), op=set (targets, site; one undo step), op=export (path .csv, or .png / .svg / .pdf: "
                 "the card in the diagram style). Areas are m2 whatever the model's units.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"read", "set", "export"}},
                                                         {"description", QStringLiteral("read (default), set, export.")}}},
                                      {"targets", targets},
                                      {"replace", prop("boolean", QStringLiteral("op=set: the targets given replace all those kept."))},
                                      {"site", QJsonObject{{"description", QStringLiteral("op=set: the site: an object id (a closed curve or a flat plate, a 45B "
                                                                                          "lot); null: none picked (the lot or the object named Site is "
                                                                                          "found again).")},
                                                           {"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "null"}}}}}},
                                      {"path", prop("string", QStringLiteral("op=export: the file (.csv, .png, .svg or .pdf)."))},
                                      {"floors", prop("boolean", QStringLiteral("read: list every floor (default true; false: totals and checks only)."))},
                                      {"image", prop("boolean", QStringLiteral("read: also answer the card as a picture (default false)."))},
                                      {"card", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"area", "structure"}},
                                                           {"description", QStringLiteral("Card 52D: which card op=export (.png / .svg / .pdf) and image=true give: area (default) "
                                                                                          "or structure: one card per StructureLayout run side by side (what to leave, the "
                                                                                          "checks against their common ranges, the panels' flatness); read with "
                                                                                          "card=structure also lists each run's quick numbers.")}}},
                                      {"system", prop("string", QStringLiteral("card=structure: only this system's runs (an id such as steel_gridshell, or a name)."))},
                                      {"dark", prop("boolean", QStringLiteral("The card on a dark ground (default false)."))}}}}}};
}

QString text(const QJsonObject& t)
{
    QStringList lines;
    const QJsonArray checks = t.value(QStringLiteral("checks")).toArray();
    const int failing = t.value(QStringLiteral("failing")).toInt();
    if (!checks.isEmpty()) lines << (failing ? QStringLiteral("targets: %1 missed").arg(failing) : QStringLiteral("targets: all met"));
    for (const auto& c : checks) {
        const QJsonObject o = c.toObject();
        lines << QStringLiteral("  %1 %2").arg(o.value(QStringLiteral("ok")).toBool() ? QStringLiteral("ok  ") : QStringLiteral("MISS"),
                                               o.value(QStringLiteral("text")).toString());
    }
    lines << QStringLiteral("gfa_m2: %1").arg(area(t.value(QStringLiteral("gfa_m2")).toDouble()));
    lines << QStringLiteral("low_headroom_m2: %1 (apart, not in the GFA)").arg(area(t.value(QStringLiteral("low_headroom_m2")).toDouble()));
    lines << QStringLiteral("footprint_m2: %1").arg(area(t.value(QStringLiteral("footprint_m2")).toDouble()));
    const QJsonValue site = t.value(QStringLiteral("site"));
    if (site.isObject()) {
        const QJsonObject s = site.toObject();
        lines << QStringLiteral("site_m2: %1 (object %2 %3, %4)")
                     .arg(area(s.value(QStringLiteral("m2")).toDouble()))
                     .arg(s.value(QStringLiteral("id")).toInt())
                     .arg(s.value(QStringLiteral("name")).toString(), s.value(QStringLiteral("found")).toString());
        lines << QStringLiteral("far: %1").arg(t.value(QStringLiteral("far")).toDouble(), 0, 'f', 2);
        lines << QStringLiteral("coverage_pct: %1").arg(t.value(QStringLiteral("coverage_pct")).toDouble(), 0, 'f', 1);
    } else {
        lines << QStringLiteral("site: none (schedule op=set site=<id of a closed curve or flat plate>); far and coverage unknown");
    }
    const QJsonArray uses = t.value(QStringLiteral("uses")).toArray();
    QStringList us;
    for (const auto& u : uses) {
        const QJsonObject o = u.toObject();
        us << QStringLiteral("%1 %2 m2 (%3 %)")
                  .arg(o.value(QStringLiteral("use")).toString(), area(o.value(QStringLiteral("m2")).toDouble()))
                  .arg(o.value(QStringLiteral("share_pct")).toDouble(), 0, 'f', 1);
    }
    if (t.value(QStringLiteral("unassigned_m2")).toDouble() >= 0.5) us << QStringLiteral("unassigned %1 m2").arg(area(t.value(QStringLiteral("unassigned_m2")).toDouble()));
    if (!us.isEmpty()) lines << QStringLiteral("uses: ") + us.join(QStringLiteral(", "));
    const QJsonArray floors = t.value(QStringLiteral("floors")).toArray();
    QString big;
    if (const QJsonObject l = t.value(QStringLiteral("largest_floor")).toObject(); !l.isEmpty())
        big = QStringLiteral(" (largest %1, %2 m2)").arg(l.value(QStringLiteral("floor")).toString(), area(l.value(QStringLiteral("m2")).toDouble()));
    lines << QStringLiteral("floors: %1").arg(t.value(QStringLiteral("floors_count")).toInt()) + big;
    for (qsizetype i = floors.size() - 1; i >= 0; --i) {
        const QJsonObject f = floors.at(i).toObject();
        QString l = QStringLiteral("  %1 at %2 m: %3 m2").arg(f.value(QStringLiteral("floor")).toString())
                        .arg(f.value(QStringLiteral("elevation_m")).toDouble(), 0, 'f', 2)
                        .arg(area(f.value(QStringLiteral("m2")).toDouble()));
        if (const double low = f.value(QStringLiteral("low_headroom_m2")).toDouble(); low >= 0.5) l += QStringLiteral(", low %1 m2").arg(area(low));
        const QJsonObject fu = f.value(QStringLiteral("uses_m2")).toObject();
        QStringList parts;
        for (auto it = fu.begin(); it != fu.end(); ++it) parts << QStringLiteral("%1 %2").arg(it.key(), area(it.value().toDouble()));
        if (!parts.isEmpty()) l += QStringLiteral(" (") + parts.join(QStringLiteral(", ")) + u')';
        if (f.value(QStringLiteral("pieces")).toInt() > 1) l += QStringLiteral(", %1 pieces").arg(f.value(QStringLiteral("pieces")).toInt());
        QStringList ids;
        for (const auto& id : f.value(QStringLiteral("ids")).toArray()) ids << QString::number(id.toInt());
        l += QStringLiteral(" [%1: %2]").arg(f.value(QStringLiteral("from")).toString(), ids.join(u' '));
        lines << l;
    }
    for (const auto& n : t.value(QStringLiteral("notes")).toArray()) lines << QStringLiteral("note: ") + n.toString();
    // Card 52C / 52D: the structures StructureLayout drew, with their quick numbers.
    for (const auto& sv : t.value(QStringLiteral("structure")).toArray()) {
        const QJsonObject s = sv.toObject();
        QString l = QStringLiteral("structure %1: %2 m of members, %3 nodes, %4 panels (%5 not flat)")
                        .arg(s.value(QStringLiteral("system")).toString())
                        .arg(s.value(QStringLiteral("total_length_m")).toDouble(), 0, 'f', 0)
                        .arg(s.value(QStringLiteral("nodes")).toInt())
                        .arg(s.value(QStringLiteral("panels")).toInt())
                        .arg(s.value(QStringLiteral("panels_not_flat")).toInt());
        if (s.contains(QStringLiteral("quick"))) l += QStringLiteral("; ") + s.value(QStringLiteral("quick")).toString();
        lines << l;
    }
    // Batch 53E: the components (architecture objects) and the curtain walls' glass.
    if (t.contains(QStringLiteral("components"))) {
        const QJsonObject c = t.value(QStringLiteral("components")).toObject();
        lines << QStringLiteral("components: %1 columns, %2 beams (%3 m), %4 railings (%5 m), %6 curtain walls (%7 m2), %8 stairs")
                     .arg(c.value(QStringLiteral("columns")).toInt())
                     .arg(c.value(QStringLiteral("beams")).toInt())
                     .arg(c.value(QStringLiteral("beams_m")).toDouble(), 0, 'f', 0)
                     .arg(c.value(QStringLiteral("railings")).toInt())
                     .arg(c.value(QStringLiteral("railings_m")).toDouble(), 0, 'f', 0)
                     .arg(c.value(QStringLiteral("curtain_walls")).toInt())
                     .arg(c.value(QStringLiteral("curtain_walls_m2")).toDouble(), 0, 'f', 0)
                     .arg(c.value(QStringLiteral("stairs")).toInt());
    }
    if (t.contains(QStringLiteral("curtain_wall"))) {
        const QJsonObject c = t.value(QStringLiteral("curtain_wall")).toObject();
        lines << QStringLiteral("curtain wall: %1 m2 glass, %2 m2 spandrels, %3 panels (%4 flat)")
                     .arg(c.value(QStringLiteral("glass_m2")).toDouble(), 0, 'f', 0)
                     .arg(c.value(QStringLiteral("spandrel_m2")).toDouble(), 0, 'f', 0)
                     .arg(c.value(QStringLiteral("panels")).toInt())
                     .arg(c.value(QStringLiteral("flat")).toInt());
    }
    return lines.join(u'\n');
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args)
{
    if (name != u"schedule") return std::nullopt;
    const QString op = args.value(QStringLiteral("op")).toString(QStringLiteral("read"));
    if (op != u"read" && op != u"set" && op != u"export") return textResult(QStringLiteral("schedule: op is read (default), set or export."), true);
    if (op == u"export" && args.value(QStringLiteral("path")).toString().isEmpty())
        return textResult(QStringLiteral("schedule op=export: give path (.csv, .png, .svg or .pdf)."), true);
    QJsonObject req = args;
    req["cmd"] = QStringLiteral("schedule");
    req["op"] = op;
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(r.value(QStringLiteral("error")).toString(QStringLiteral("refused")), true);
    QJsonObject table = r.value(QStringLiteral("table")).toObject();
    if (!args.value(QStringLiteral("floors")).toBool(true)) table.remove(QStringLiteral("floors"));
    QString out;
    if (op == u"set") out = r.value(QStringLiteral("said")).toString() + u'\n';
    if (op == u"export") out = QStringLiteral("written: %1\n").arg(r.value(QStringLiteral("path")).toString());
    out += text(table);
    if (const QString q = r.value(QStringLiteral("structure_quick")).toString(); !q.isEmpty()) out += u'\n' + q;  // card 52D
    QJsonArray content{QJsonObject{{"type", "text"}, {"text", out}}};
    if (r.contains(QStringLiteral("png"))) content.append(QJsonObject{{"type", "image"}, {"data", r.value(QStringLiteral("png")).toString()}, {"mimeType", "image/png"}});
    return QJsonObject{{"content", content}};
}

}  // namespace dnmcp::schedule
