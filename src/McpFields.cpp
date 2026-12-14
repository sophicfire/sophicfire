// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62D: MCP's fields (McpFields.h).
#include "McpFields.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

namespace dnmcp::fields {

const char* const kInstructions =
    "\n\nFields (card 62D): a field object gives every point a value 0..1, to vary a change over space. Say the intent as a "
    "field: 'gets bigger from left to right' is a Linear field (Start at the left, End at the right); 'open near the "
    "entrance' or 'only here' is a Sphere field round that place; 'within this block' a Box; 'turning more as it goes "
    "round' a Radial (Mode=Angle); 'near the path' a Curve field; 'near the existing building' an Object field (card 44C's "
    "distance); 'irregular' Noise; 'as in this drawing' an Image. fields op=add kind= params={...} makes one (values not "
    "given suit the objects in around=[ids]); op=add id=<field> kind= adds a layer on it (Blend=Multiply by default: "
    "linear x sphere is 'bigger to the right, but only near the entrance'; Add, Max, Min, Subtract, Invert; Strength, a "
    "Remap curve and ClampMin / ClampMax per layer). op=sample id= points=[[x,y,z],...] gives the values. Mask a modifier "
    "layer: fields op=mask object=<id> layer=m1 id=<field> (or modifiers op=set params={\"Mask\": \"#<field>\"}): the layer "
    "works only as strongly as the field says (a twist only inside a sphere). Change the field later (op=set, or move it) "
    "and the masked objects follow.";

const char* const kExampleArguments =
    "{\"op\": \"add\", \"kind\": \"Sphere\", \"params\": {\"Center\": [0, 0, 20], \"Radius\": 8, \"Falloff\": 4}}";
const char* const kExampleNote =
    "A sphere field round (0,0,20): 1 within 4 of it, falling to 0 at 8. fields op=mask object=3 layer=m1 id=<it> makes "
    "object 3's first modifier layer work only there; op=sample id=<it> points=[[0,0,20],[0,0,26]] gives 1 and 0.25.";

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
        for (const auto& x : v.toArray()) parts << QString::number(x.toDouble(), 'g', 6);
        return parts.join(QLatin1Char(','));
    }
    return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
}

QString fieldText(const QJsonObject& o)
{
    QStringList out;
    const QJsonArray layers = o.value(QStringLiteral("layers")).toArray();
    QString head = QStringLiteral("field object %1").arg(qint64(o.value(QStringLiteral("id")).toDouble()));
    if (!o.value(QStringLiteral("name")).toString().isEmpty()) head += QStringLiteral(" \"%1\"").arg(o.value(QStringLiteral("name")).toString());
    head += QStringLiteral(": %1 layer%2 (worked out in order)").arg(layers.size()).arg(layers.size() == 1 ? QString() : QStringLiteral("s"));
    const QJsonArray masks = o.value(QStringLiteral("masks")).toArray();
    if (!masks.isEmpty()) {
        QStringList m;
        for (const auto& x : masks) m << QString::number(qint64(x.toDouble()));
        head += QStringLiteral("; masks modifier layers of object%1 %2").arg(masks.size() == 1 ? QString() : QStringLiteral("s"), m.join(QStringLiteral(", ")));
    }
    out << head;
    for (const auto& lv : layers) {
        const QJsonObject l = lv.toObject();
        QStringList ps;
        const QJsonObject values = l.value(QStringLiteral("values")).toObject();
        for (auto it = values.begin(); it != values.end(); ++it) ps << it.key() + QLatin1Char('=') + valueText(it.value());
        QString strength;
        if (l.value(QStringLiteral("strength")).toDouble(1) != 1) strength = QStringLiteral(" Strength=%1").arg(l.value(QStringLiteral("strength")).toDouble());
        out << QStringLiteral("  %1 %2 %3 Blend=%4%5%6: %7")
                   .arg(l.value(QStringLiteral("index")).toInt())
                   .arg(l.value(QStringLiteral("id")).toString(), l.value(QStringLiteral("kind")).toString(), l.value(QStringLiteral("blend")).toString(), strength,
                        l.value(QStringLiteral("on")).toBool(true) ? QString() : QStringLiteral(" (off)"), ps.join(QLatin1Char(' ')));
    }
    return out.join(QLatin1Char('\n'));
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "fields"},
            {"description",
             QStringLiteral("Field objects: layered falloffs that give every point a value 0..1, to vary a change over space. op=list (default) "
                            "the field objects and their layers; op=kinds every kind, its values and the sentences that ask for it; op=add "
                            "kind=Sphere|Box|Linear|Radial|Curve|Object|Noise|Image params={...} [around=[ids]] [name=] makes a field object "
                            "(values not given suit the objects in around, or a 10-unit cube at the origin); op=add id=<field> kind= params= "
                            "adds a layer on top (Blend=Multiply unless given); op=set id= layer= params={...}; op=remove id= layer=; op=move "
                            "id= layer= to=; op=sample id= points=[[x,y,z],...] [layers=true] the values there; op=mask object=<id> layer=<m1> "
                            "id=<field> (id=0: no mask) makes that modifier layer work only as strongly as the field says. Layer values: "
                            "Blend (Add, Multiply, Max, Min, Subtract, Invert), Strength, On, Remap (\"0,0;0.5,1;1,0\"), ClampMin, ClampMax, "
                            "and the kind's own (Center, Radius, Falloff, Size, Start, End, Axis, Mode, Angle, Curve/Target \"#id\", Scale, "
                            "Seed, Octaves, Origin, Width, Height, Image \"<file>\"). layer= is the layer's id (\"f2\"), index or a kind only one "
                            "layer has. list, kinds and sample are Read Only; the others need Modeling, each one undo step.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"},
                                                         {"enum", QJsonArray{"list", "kinds", "add", "set", "remove", "move", "sample", "mask"}},
                                                         {"description", "What to do (default list)."}}},
                                      {"id", prop("integer", QStringLiteral("The field object (op=list lists them); op=mask: the field (0: none)."))},
                                      {"kind", prop("string", QStringLiteral("add: Sphere, Box, Linear, Radial, Curve, Object, Noise or Image."))},
                                      {"layer", prop("string", QStringLiteral("The field's layer (\"f2\", an index); op=mask: the modifier layer (\"m1\")."))},
                                      {"params", prop("object", QStringLiteral("add, set: values by name ({\"Center\": [0,0,5], \"Radius\": 4, \"Blend\": \"Multiply\", \"Target\": \"#12\"})."))},
                                      {"around", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", "add: objects whose box the defaults suit."}}},
                                      {"name", prop("string", QStringLiteral("add: the new field object's name."))},
                                      {"to", prop("integer", QStringLiteral("move: the new place (0 is worked out first)."))},
                                      {"points", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}}},
                                                             {"description", "sample: the points [[x,y,z], ...]."}}},
                                      {"layers", prop("boolean", QStringLiteral("sample: each layer's own value too."))},
                                      {"object", prop("integer", QStringLiteral("mask: the object whose modifier layer is masked."))}}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"fields") return std::nullopt;
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("fields");
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("fields: ") + r.value(QStringLiteral("error")).toString(), true);
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    QStringList out;
    if (op == u"kinds") {
        for (const auto& kv : r.value(QStringLiteral("kinds")).toArray()) {
            const QJsonObject k = kv.toObject();
            QStringList vals;
            for (const auto& v : k.value(QStringLiteral("values")).toArray()) vals << v.toString();
            out << QStringLiteral("%1: %2. Say: %3. Values: %4").arg(k.value(QStringLiteral("kind")).toString(), k.value(QStringLiteral("about")).toString(),
                                                                   k.value(QStringLiteral("say")).toString(), vals.join(QStringLiteral(", ")));
        }
        out << QStringLiteral("Blend modes (each layer on what the layers before it made, starting from 0): Add, Multiply, Max, Min, Subtract, Invert.");
        return textResult(out.join(QLatin1Char('\n')));
    }
    if (op == u"sample") {
        const QJsonArray pts = r.value(QStringLiteral("points")).toArray(), vals = r.value(QStringLiteral("values")).toArray();
        const QJsonArray per = r.value(QStringLiteral("layer_values")).toArray();
        out << QStringLiteral("field object %1 at %2 point%3:").arg(qint64(r.value(QStringLiteral("id")).toDouble())).arg(vals.size()).arg(vals.size() == 1 ? QString() : QStringLiteral("s"));
        for (int i = 0; i < vals.size(); ++i) {
            QString line = QStringLiteral("  [%1] %2").arg(valueText(pts.at(i)), QString::number(vals.at(i).toDouble(), 'g', 6));
            if (i < per.size()) line += QStringLiteral("  (layers: %1)").arg(valueText(per.at(i)));
            out << line;
        }
        return textResult(out.join(QLatin1Char('\n')));
    }
    if (r.contains(QStringLiteral("note"))) out << r.value(QStringLiteral("note")).toString();
    for (const auto& p : r.value(QStringLiteral("problems")).toArray()) out << QStringLiteral("problem: ") + p.toString();
    for (const auto& f : r.value(QStringLiteral("fields")).toArray()) out << fieldText(f.toObject());
    if (op == u"list" && r.value(QStringLiteral("fields")).toArray().isEmpty()) out << QStringLiteral("No field objects (op=add makes one).");
    if (op != u"list") out << QStringLiteral("(one undo step; screenshot to look at the result)");
    return textResult(out.join(QLatin1Char('\n')));
}

}  // namespace dnmcp::fields
