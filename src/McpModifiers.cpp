// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62A: MCP's modifiers (McpModifiers.h).
#include "McpModifiers.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace dnmcp::modifiers {

const char* const kInstructions =
    "\n\nModifier stacks (card 62A): to change a shape by a value, prefer a modifier over building it again. modifiers "
    "op=add id= type=Bend|Twist|Taper|Cage|Flow|Shell|Mirror|Repeat|RadialRepeat|RepeatAlongCurve|Smooth|Fillet|Chamfer|MorphBlend "
    "params={...} puts a layer on any object (curve, surface, polysurface, SubD, mesh); its other values suit the object. "
    "Later, op=set id= layer=m2 params={\"Degrees\": 60} changes one value and the stack works out again from that layer. "
    "The object keeps its base: op=edit_base on=true shows it and commands then change the base; on=false works the "
    "stack out on it again. op=toggle, op=move to=, op=remove, op=collapse (bake). get_object lists the stack. A command "
    "that changes the result itself (not a move, turn or scale) bakes the stack first. Reference copies (card 62B): 'Copy "
    "Reference=Yes' (and the arrays' Reference=Yes) makes copies that share the original's base and layers; each can add "
    "its own layers after the shared ones (op=list marks them shared); editing the base of any of them changes all. "
    "MakeUnique ends the sharing; SelReferences selects them.";

const char* const kExampleArguments = "{\"op\": \"add\", \"id\": 3, \"type\": \"Twist\", \"params\": {\"Degrees\": 90}}";
const char* const kExampleNote =
    "Object 3 twisted 90 degrees about its height as a layer (m1) of its modifier stack; op=set id=3 layer=m1 "
    "params={\"Degrees\": 45} changes it, op=types lists every type's values.";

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
        const QJsonArray a = v.toArray();
        if (!a.isEmpty() && a.at(0).isArray()) return QStringLiteral("%1 points").arg(a.size());
        QStringList parts;
        for (const auto& x : a) parts << QString::number(x.toDouble(), 'g', 6);
        return parts.join(QLatin1Char(','));
    }
    return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
}

QString stackText(const QJsonObject& o)
{
    QStringList out;
    const QJsonArray layers = o.value(QStringLiteral("layers")).toArray();
    out << QStringLiteral("object %1: %2").arg(qint64(o.value(QStringLiteral("id")).toDouble()))
               .arg(layers.isEmpty() ? QStringLiteral("no modifiers")
                                     : QStringLiteral("base %1%2, %3 layers (applied in this order)")
                                           .arg(o.value(QStringLiteral("base")).toString(),
                                                o.value(QStringLiteral("editing_base")).toBool() ? QStringLiteral(" (being edited: shown instead of the result)") : QString())
                                           .arg(layers.size()));
    // Card 62B: a reference copy says what it shares, and its shared layers are marked.
    if (o.contains(QStringLiteral("sharing"))) out << QStringLiteral("  ") + o.value(QStringLiteral("sharing")).toString() +
                                                          QStringLiteral(" (a change to the base or a shared layer is made on all of them)");
    for (const auto& lv : layers) {
        const QJsonObject l = lv.toObject();
        QStringList ps;
        const QJsonObject params = l.value(QStringLiteral("params")).toObject();
        for (auto it = params.begin(); it != params.end(); ++it) ps << it.key() + QLatin1Char('=') + valueText(it.value());
        out << QStringLiteral("  %1 %2 %3%4: %5%6")
                   .arg(l.value(QStringLiteral("index")).toInt())
                   .arg(l.value(QStringLiteral("id")).toString(), l.value(QStringLiteral("type")).toString(),
                        (l.value(QStringLiteral("on")).toBool(true) ? QString() : QStringLiteral(" (off)")) +
                            (l.value(QStringLiteral("shared")).toBool() ? QStringLiteral(" (shared)") : QString()),
                        ps.join(QLatin1Char(' ')),
                        (l.contains(QStringLiteral("mask")) ? QStringLiteral("  mask: ") + l.value(QStringLiteral("mask")).toString() : QString()) +  // card 62D
                            (l.contains(QStringLiteral("problem")) ? QStringLiteral("  [") + l.value(QStringLiteral("problem")).toString() + QLatin1Char(']') : QString()));
    }
    return out.join(QLatin1Char('\n'));
}

QString typesText(const QJsonArray& types)
{
    QStringList out;
    for (const auto& tv : types) {
        const QJsonObject t = tv.toObject();
        out << QStringLiteral("%1%2: %3").arg(t.value(QStringLiteral("type")).toString(),
                                              t.contains(QStringLiteral("done")) ? QStringLiteral(" (not done yet)") : QString(),
                                              t.value(QStringLiteral("about")).toString());
        for (const auto& pv : t.value(QStringLiteral("params")).toArray()) {
            const QJsonObject p = pv.toObject();
            QString range;
            if (p.contains(QStringLiteral("range")))
                range = QStringLiteral(" [%1 .. %2]").arg(p.value(QStringLiteral("range")).toArray().at(0).toDouble()).arg(p.value(QStringLiteral("range")).toArray().at(1).toDouble());
            out << QStringLiteral("    %1 (%2)%3: %4").arg(p.value(QStringLiteral("name")).toString(), p.value(QStringLiteral("type")).toString(), range,
                                                         p.value(QStringLiteral("about")).toString());
        }
    }
    return out.join(QLatin1Char('\n'));
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "modifiers"},
            {"description",
             QStringLiteral("An object's modifier stack: its base (the shape as made, still editable) and layers applied to it in order, each with "
                            "named values. op=list (default) id= the stack; op=types every type and its values; op=add id= (or ids=) type= "
                            "params={...} [at=] adds a layer (Bend, Twist, Taper, Cage, Flow, Shell, Mirror, Repeat, RadialRepeat, "
                            "RepeatAlongCurve, Smooth, Fillet, Chamfer, MorphBlend; values not given suit the object; MorphBlend: Target=\"#id\" a shape of the "
                            "same topology and Weight 0..1, or Option=\"Group/B\" for the same place in another design option); "
                            "op=set id= layer= params={...}; "
                            "op=toggle id= layer= [on=]; op=move id= layer= to=; op=remove id= layer=; op=collapse id= [layer=] (that layer "
                            "and those before it baked into the base; no layer: the whole stack, an ordinary object again); op=edit_base "
                            "id= on=true|false (the base shown and changed by commands, then the stack worked out on it). layer= is the "
                            "layer's id (\"m2\"), its index or a type only one layer has. Values: numbers, true/false, [x,y,z], \"#id\" for "
                            "a curve or surface object (Flow's Base / Target, RepeatAlongCurve's Path), edge names from list_edges for "
                            "Fillet / Chamfer Edges (\"side.north|top\"; with no Edges given, op=add takes the edges select_parts picked on "
                            "that object; the names are those of the layer's input, the shape after the layers before it); Mask=\"#id\" on any layer: a field object (card 62D, the fields tool) "
                            "scales how strongly the layer works at each place (\"None\" takes it off). On a cloner (card 62E) the layers are its "
                            "effectors: op=add type=Random|Index|Field|Aim|Push|Snap, op=set layer=e1 (layer=\"cloner\": its own values), "
                            "toggle, move, remove; op=types with its id lists them. op=cutters [id=] (card DCUT-LIST) lists the DrawCut cutters (of "
                            "that object, or all in the scene): each one's id, name, the object it cuts, shape, mode, whether its frame is "
                            "shown and its cut on; change them with run_command 'EditCutters Cutters=#id Cut=Off|On Frame=Hide|Show "
                            "Name=... Duplicate Delete' or 'ApplyCutters Cutters=#id' (bakes only that cut). list, types and cutters are Read "
                            "Only; the others need Modeling, each one undo step.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"},
                                                         {"enum", QJsonArray{"list", "types", "add", "set", "move", "toggle", "remove", "collapse", "edit_base", "cutters"}},
                                                         {"description", "What to do (default list)."}}},
                                      {"id", prop("integer", QStringLiteral("The object (get_scene lists them)."))},
                                      {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", "add: several objects, each its own layer."}}},
                                      {"type", prop("string", QStringLiteral("add: the modifier's type (op=types lists them)."))},
                                      {"layer", prop("string", QStringLiteral("The layer: its id (\"m2\"), index (\"1\") or a type only one layer has."))},
                                      {"params", prop("object", QStringLiteral("add, set: values by name ({\"Degrees\": 60, \"Start\": [0,0,0], \"Keep\": true, \"Path\": \"#12\"})."))},
                                      {"at", prop("integer", QStringLiteral("add: the place in the stack (default last)."))},
                                      {"to", prop("integer", QStringLiteral("move: the new place (0 is applied first)."))},
                                      {"on", prop("boolean", QStringLiteral("toggle: on or off (default: flipped); edit_base: start (true) or end (false) editing the base."))}}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"modifiers") return std::nullopt;
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("modifiers");
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("modifiers: ") + r.value(QStringLiteral("error")).toString(), true);
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    if (op == u"types") return textResult(typesText(r.value(QStringLiteral("types")).toArray()));
    if (op == u"cutters") {  // card DCUT-LIST
        QStringList lines;
        for (const auto& cv : r.value(QStringLiteral("cutters")).toArray()) {
            const QJsonObject c = cv.toObject();
            const QJsonValue t = c.value(QStringLiteral("target"));
            lines << QStringLiteral("cutter %1 '%2': %3 %4, cuts %5; frame %6, cut %7")
                         .arg(qint64(c.value(QStringLiteral("cutter")).toDouble()))
                         .arg(c.value(QStringLiteral("name")).toString(), c.value(QStringLiteral("shape")).toString(QStringLiteral("(no recipe)")),
                              c.value(QStringLiteral("mode")).toString(),
                              t.isDouble() ? QStringLiteral("object %1 '%2'").arg(qint64(t.toDouble())).arg(c.value(QStringLiteral("target_name")).toString()) : t.toString(),
                              c.value(QStringLiteral("shown")).toBool() ? QStringLiteral("shown") : QStringLiteral("hidden"),
                              c.value(QStringLiteral("cut")).toBool() ? QStringLiteral("on") : QStringLiteral("off"));
        }
        if (lines.isEmpty()) lines << QStringLiteral("No DrawCut cutters.");
        return textResult(lines.join(QLatin1Char('\n')));
    }
    QStringList out;
    if (r.contains(QStringLiteral("added"))) out << QStringLiteral("added %1").arg(r.value(QStringLiteral("added")).toString());
    if (r.contains(QStringLiteral("note"))) out << r.value(QStringLiteral("note")).toString();
    for (const auto& p : r.value(QStringLiteral("problems")).toArray()) out << QStringLiteral("problem: ") + p.toString();
    for (const auto& o : r.value(QStringLiteral("objects")).toArray()) out << stackText(o.toObject());
    if (op != u"list") out << QStringLiteral("(one undo step; get_object or screenshot to look at the result)");
    return textResult(out.join(QLatin1Char('\n')));
}

}  // namespace dnmcp::modifiers
