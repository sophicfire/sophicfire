// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62E: MCP's cloners (McpCloners.h).
#include "McpCloners.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

namespace dnmcp::cloners {

const char* const kInstructions =
    "\n\nCloners (card 62E): many copies of one or a few objects, laid out and varied by values, not modelled one by one. "
    "cloners op=add sources=[ids] mode=Linear|Radial|Grid|Honeycomb|Curve|Surface|Object params={...} makes a cloner "
    "(several sources are variants: Variants=Turn, Random, Field or First; the sources are hidden; the clones are block "
    "instances, so thousands stay quick). Effectors are its layers, through the modifiers tool on its id: modifiers op=add "
    "id=<cloner> type=Random|Index|Field|Aim|Push|Snap params={...}; each has Strength and a Mask field, and sets Position, "
    "Rotation, ScaleFrom/ScaleTo (by its value 0..1), Variant (switch where value x amount >= Threshold), Hide and Colour. "
    "Say the intent with fields (the fields tool): 'windows bigger from left to right' = a Linear field and a Field effector "
    "with ScaleFrom/ScaleTo; 'the windows near the entrance open' = a Sphere field and a Field effector with Variant=2. To "
    "change the result later, change a value (cloners op=set, modifiers op=set layer=e1) or move a field; editing a source "
    "changes every clone. get_object lists the clones (index, place, scale, turn, variant); cloners op=clones pages through "
    "many. cloners op=bake as=instances|objects makes them plain.";

const char* const kExampleArguments =
    "{\"op\": \"add\", \"sources\": [3], \"mode\": \"Grid\", \"params\": {\"CountX\": 8, \"CountY\": 1, \"CountZ\": 4, \"SpacingX\": 3000, \"SpacingZ\": 4000}}";
const char* const kExampleNote =
    "Object 3 cloned 8 x 4 in the x-z plane, 3000 apart across and 4000 up (a facade's windows), as one cloner object of "
    "block instances; modifiers op=add id=<cloner> type=Field params={\"Field\": \"#<field>\", \"ScaleFrom\": 0.6, \"ScaleTo\": 1.2} "
    "then sizes them by a field.";

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString valueText(const QJsonValue& v)
{
    if (v.isBool()) return v.toBool() ? QStringLiteral("Yes") : QStringLiteral("No");
    if (v.isDouble()) return QString::number(v.toDouble(), 'g', 6);
    if (v.isString()) return v.toString();
    if (v.isArray()) {
        QStringList parts;
        for (const auto& x : v.toArray()) parts << (x.isDouble() ? QString::number(x.toDouble(), 'g', 6) : valueText(x));
        return QStringLiteral("[") + parts.join(QLatin1Char(',')) + QStringLiteral("]");
    }
    return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
}

QString cloneLine(const QJsonObject& c)
{
    QString s = QStringLiteral("    #%1 at %2 scale %3 variant %4").arg(c.value(QStringLiteral("index")).toInt()).arg(valueText(c.value(QStringLiteral("at"))),
                                                                                                             valueText(c.value(QStringLiteral("scale"))))
                    .arg(c.value(QStringLiteral("variant")).toInt());
    if (c.contains(QStringLiteral("turn"))) s += QStringLiteral(" turn %1").arg(valueText(c.value(QStringLiteral("turn"))));
    if (c.contains(QStringLiteral("visible"))) s += QStringLiteral(" (hidden)");
    if (c.contains(QStringLiteral("colour"))) s += QStringLiteral(" colour %1").arg(c.value(QStringLiteral("colour")).toString());
    return s;
}

QString clonerText(const QJsonObject& o)
{
    QStringList out;
    QString head = QStringLiteral("cloner %1").arg(qint64(o.value(QStringLiteral("id")).toDouble()));
    if (!o.value(QStringLiteral("name")).toString().isEmpty()) head += QStringLiteral(" \"%1\"").arg(o.value(QStringLiteral("name")).toString());
    head += QStringLiteral(": %1, %2 clones (%3 shown)").arg(o.value(QStringLiteral("mode")).toString()).arg(o.value(QStringLiteral("count")).toInt()).arg(o.value(QStringLiteral("shown")).toInt());
    out << head;
    QStringList vals;
    const QJsonObject values = o.value(QStringLiteral("values")).toObject();
    for (auto it = values.begin(); it != values.end(); ++it) vals << it.key() + QLatin1Char('=') + valueText(it.value());
    out << QStringLiteral("  values: ") + vals.join(QLatin1Char(' '));
    QStringList srcs;
    for (const auto& s : o.value(QStringLiteral("sources")).toArray())
        srcs << QStringLiteral("variant %1 = object %2").arg(s.toObject().value(QStringLiteral("variant")).toInt()).arg(valueText(s.toObject().value(QStringLiteral("object"))));
    out << QStringLiteral("  sources: ") + srcs.join(QStringLiteral(", "));
    for (const auto& e : o.value(QStringLiteral("effectors")).toArray()) out << QStringLiteral("  effector ") + e.toString();
    QStringList pv;
    const QJsonObject per = o.value(QStringLiteral("per_variant")).toObject();
    for (auto it = per.begin(); it != per.end(); ++it) pv << QStringLiteral("variant %1: %2").arg(it.key()).arg(it.value().toInt());
    if (!pv.isEmpty()) out << QStringLiteral("  ") + pv.join(QStringLiteral(", ")) + QStringLiteral("; scale %1").arg(valueText(o.value(QStringLiteral("scale_range"))));
    for (const char* key : {"clones", "first_clones", "last_clones"})
        for (const auto& c : o.value(QLatin1String(key)).toArray()) out << cloneLine(c.toObject());
    if (o.contains(QStringLiteral("more"))) out << QStringLiteral("  ... ") + o.value(QStringLiteral("more")).toString();
    return out.join(QLatin1Char('\n'));
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "cloners"},
            {"description",
             QStringLiteral("Cloner objects: one or a few sources (variants) laid out by a mode and drawn as block instances, changed by effectors. "
                            "op=modes every mode and effector kind with its values; op=list [id=] the cloners summed up (mode, values, sources, "
                            "effectors, clones per variant); op=clones id= [from=] [count=] the clones one by one (index, place, scale, turn, "
                            "variant); op=add sources=[ids] mode=Linear|Radial|Grid|Honeycomb|Curve|Surface|Object params={...} [effectors=[{type, "
                            "params}]] [hide_sources=true] [reference=false: clone 62B reference copies] [name=] makes one (Origin defaults to the "
                            "first source's middle); op=set id= params={...} its own values (Mode too: Count, Spacing, Direction, Origin, CountX/Y/Z, "
                            "SpacingX/Y/Z, Plane, Radius, Angle, Normal, Curve/Surface/Object \"#id\", MinSpacing, Where, Align, Variants, Seed, "
                            "VariantField \"#<field>\"); op=bake id= as=instances|objects makes the clones plain. Effectors: the modifiers tool on the "
                            "cloner's id (op=add type=Random|Index|Field|Aim|Push|Snap, op=set layer=e1, toggle, move, remove). modes, list and "
                            "clones are Read Only; the others need Modeling, each one undo step.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"},
                                                         {"enum", QJsonArray{"modes", "list", "clones", "add", "set", "bake"}},
                                                         {"description", "What to do (default list)."}}},
                                      {"id", prop("integer", QStringLiteral("The cloner (op=list lists them)."))},
                                      {"sources", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", "add: the objects to clone (several: variants)."}}},
                                      {"mode", prop("string", QStringLiteral("add: Linear, Radial, Grid, Honeycomb, Curve, Surface or Object."))},
                                      {"params", prop("object", QStringLiteral("add, set: values by name ({\"CountX\": 8, \"SpacingX\": 3000, \"Curve\": \"#12\", \"Variants\": \"First\"})."))},
                                      {"effectors", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}},
                                                                {"description", "add: effectors to put on at once, [{\"type\": \"Field\", \"params\": {...}}]."}}},
                                      {"hide_sources", prop("boolean", QStringLiteral("add: hide the sources (default true)."))},
                                      {"reference", prop("boolean", QStringLiteral("add: clone 62B reference copies of the sources (default false)."))},
                                      {"name", prop("string", QStringLiteral("add: the cloner's name (default Cloner)."))},
                                      {"from", prop("integer", QStringLiteral("clones: the first clone listed (default 0)."))},
                                      {"count", prop("integer", QStringLiteral("clones: how many (default 200, at most 1000)."))},
                                      {"as", prop("string", QStringLiteral("bake: instances (default) or objects."))}}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"cloners") return std::nullopt;
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("cloners");
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("cloners: ") + r.value(QStringLiteral("error")).toString(), true);
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    QStringList out;
    if (op == u"modes") {
        const QJsonObject k = r.value(QStringLiteral("kinds")).toObject();
        for (const char* part : {"modes", "effectors"}) {
            out << (QLatin1String(part) == QLatin1String("modes") ? QStringLiteral("Modes (cloners op=add mode=):") : QStringLiteral("Effectors (modifiers op=add id=<cloner> type=):"));
            for (const auto& mv : k.value(QLatin1String(part)).toArray()) {
                const QJsonObject m = mv.toObject();
                QStringList ps;
                for (const auto& pv : m.value(QStringLiteral("params")).toArray())
                    ps << QStringLiteral("%1 (%2, default %3): %4").arg(pv.toObject().value(QStringLiteral("name")).toString(), pv.toObject().value(QStringLiteral("type")).toString(),
                                                                       pv.toObject().value(QStringLiteral("default")).toString(), pv.toObject().value(QStringLiteral("about")).toString());
                out << QStringLiteral("  %1: %2").arg(m.value(QStringLiteral("type")).toString(), m.value(QStringLiteral("about")).toString());
                for (const QString& p : ps) out << QStringLiteral("      ") + p;
            }
        }
        return textResult(out.join(QLatin1Char('\n')));
    }
    if (op == u"clones") {
        out << QStringLiteral("cloner %1: %2 clones; from %3:").arg(qint64(r.value(QStringLiteral("id")).toDouble())).arg(qint64(r.value(QStringLiteral("total")).toDouble())).arg(r.value(QStringLiteral("from")).toInt());
        for (const auto& c : r.value(QStringLiteral("clones")).toArray()) out << cloneLine(c.toObject());
        if (r.contains(QStringLiteral("next"))) out << QStringLiteral("  (more: from=%1)").arg(r.value(QStringLiteral("next")).toInt());
        return textResult(out.join(QLatin1Char('\n')));
    }
    if (r.contains(QStringLiteral("note"))) out << r.value(QStringLiteral("note")).toString();
    for (const auto& p : r.value(QStringLiteral("problems")).toArray()) out << QStringLiteral("problem: ") + p.toString();
    for (const auto& c : r.value(QStringLiteral("cloners")).toArray()) out << clonerText(c.toObject());
    if (op == u"list" && r.value(QStringLiteral("cloners")).toArray().isEmpty()) out << QStringLiteral("No cloners (op=add makes one).");
    if (op == u"bake") {
        QStringList ids;
        for (const auto& m : r.value(QStringLiteral("made")).toArray()) ids << QString::number(qint64(m.toDouble()));
        if (ids.size() > 40) ids = ids.mid(0, 40) << QStringLiteral("...");
        out << QStringLiteral("made: ") + ids.join(QStringLiteral(", "));
    }
    if (op != u"list") out << QStringLiteral("(one undo step; screenshot to look at the result)");
    return textResult(out.join(QLatin1Char('\n')));
}

}  // namespace dnmcp::cloners
