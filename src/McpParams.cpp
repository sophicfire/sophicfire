// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62C: MCP's params and relations op=keep | release | list_kept (McpParams.h).
#include "McpParams.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

namespace dnmcp::params {

const char* const kInstructions =
    "\n\nLive parameters (card 62C): to change a result, change a named parameter rather than the geometry. params op=define "
    "name=\"floor_h\" value=3.6 (or expr=\"floor_h * 3\"; names may be Chinese: 层高) makes one; op=link id= expr= binds an "
    "object's number to an expression: modifier=\"m2.Degrees\", history=\"distance\" (set_history_value's keys), slider= (a node "
    "graph slider) or transform=x|y|z|rotate|scale (pivot=, axis=). op=set name= value= then works out everything reading it in "
    "order as one undo step, and the answer lists the objects it changed. op=drive name= from= points=[[0,0],[1,90]] maps one "
    "parameter to another (a door's 0..1 opening to its angle). A cycle is refused and named. Kept relations: relations "
    "op=keep ids=[A, B] makes the relation read between them a constraint (A's face on B's: when B moves or is pushed, A "
    "follows; relation=contact|coaxial|follow, or relation=aim with point=); op=list_kept says which hold and why one stopped; "
    "op=release.";

const char* const kExampleArguments = "{\"op\": \"set\", \"name\": \"层高\", \"value\": 4}";
const char* const kExampleNote =
    "The parameter 层高 set to 4: every parameter, link, history child and kept constraint reading it worked out again in one "
    "undo step; the answer lists the objects changed (op=list shows what each parameter affects).";

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString number(double v) { return QString::number(v, 'g', 6); }

QString idsText(const QJsonArray& a)
{
    QStringList ids;
    for (const auto& v : a) ids << QString::number(qint64(v.toDouble()));
    return ids.isEmpty() ? QStringLiteral("none") : ids.join(QStringLiteral(", "));
}

QString listText(const QJsonObject& r)
{
    QStringList out;
    const QJsonArray ps = r.value(QStringLiteral("params")).toArray();
    out << (ps.isEmpty() ? QStringLiteral("No parameters (op=define makes one).") : QStringLiteral("%1 parameters:").arg(ps.size()));
    for (const auto& pv : ps) {
        const QJsonObject p = pv.toObject();
        QString line = QStringLiteral("  %1 = %2").arg(p.value(QStringLiteral("name")).toString(), number(p.value(QStringLiteral("value")).toDouble()));
        if (p.contains(QStringLiteral("expr"))) line += QStringLiteral("  (= %1)").arg(p.value(QStringLiteral("expr")).toString());
        if (p.contains(QStringLiteral("driven"))) {
            const QJsonObject d = p.value(QStringLiteral("driven")).toObject();
            QStringList pts;
            for (const auto& q : d.value(QStringLiteral("points")).toArray())
                pts << QStringLiteral("[%1, %2]").arg(number(q.toArray().at(0).toDouble()), number(q.toArray().at(1).toDouble()));
            line += QStringLiteral("  (driven by %1 through %2)").arg(d.value(QStringLiteral("from")).toString(), pts.join(QStringLiteral(" ")));
        }
        line += QStringLiteral("; affects objects %1").arg(idsText(p.value(QStringLiteral("affects")).toArray()));
        out << line;
    }
    const QJsonArray ls = r.value(QStringLiteral("links")).toArray();
    if (!ls.isEmpty()) out << QStringLiteral("%1 links:").arg(ls.size());
    for (const auto& lv : ls) {
        const QJsonObject l = lv.toObject();
        QString line = QStringLiteral("  %1 %2 = %3").arg(l.value(QStringLiteral("id")).toString(), l.value(QStringLiteral("target")).toString(),
                                                         l.value(QStringLiteral("expr")).toString());
        if (l.contains(QStringLiteral("value"))) line += QStringLiteral(" = %1").arg(number(l.value(QStringLiteral("value")).toDouble()));
        if (l.contains(QStringLiteral("problem"))) line += QStringLiteral("  [%1]").arg(l.value(QStringLiteral("problem")).toString());
        out << line;
    }
    if (r.contains(QStringLiteral("error"))) out << QStringLiteral("problem: ") + r.value(QStringLiteral("error")).toString();
    return out.join(QLatin1Char('\n'));
}

QString changeText(const QJsonObject& r)
{
    QStringList out;
    for (const auto& n : r.value(QStringLiteral("notes")).toArray()) out << n.toString();
    for (const auto& p : r.value(QStringLiteral("problems")).toArray()) out << QStringLiteral("problem: ") + p.toString();
    out << QStringLiteral("objects changed: %1 (one undo step; screenshot to look)").arg(idsText(r.value(QStringLiteral("changed")).toArray()));
    if (r.contains(QStringLiteral("list"))) out << listText(r.value(QStringLiteral("list")).toObject());
    return out.join(QLatin1Char('\n'));
}

QString constraintsText(const QJsonObject& r)
{
    QStringList out;
    if (r.contains(QStringLiteral("kept"))) {
        const QString id = r.value(QStringLiteral("kept")).toString();
        out << QStringLiteral("kept as %1").arg(id);
        // Card 62F (scoring): with no face contact read, keep falls back to follow, which tracks B's frame only.
        for (const auto& cv : r.value(QStringLiteral("constraints")).toArray())
            if (cv.toObject().value(QStringLiteral("words")).toString().startsWith(id + QStringLiteral(" (follow")))
                out << QStringLiteral("note: %1 is a follow: A moves and turns with B, but a change of B's shape (push_face, its base) "
                                      "does not move A. To keep A on a face of B: relation=contact face_a=<A's face> face_b=<B's face> "
                                      "(list_faces names them; the faces need not overlap, A's face is laid on B's face's plane).").arg(id);
    }
    if (r.contains(QStringLiteral("released"))) out << QStringLiteral("released %1").arg(r.value(QStringLiteral("released")).toInt());
    const QJsonArray cs = r.value(QStringLiteral("constraints")).toArray();
    out << (cs.isEmpty() ? QStringLiteral("No kept relations.") : QStringLiteral("%1 kept relations:").arg(cs.size()));
    for (const auto& cv : cs) {
        const QJsonObject c = cv.toObject();
        out << QStringLiteral("  %1: %2").arg(c.value(QStringLiteral("words")).toString(),
                                             c.value(QStringLiteral("holds")).toBool() ? QStringLiteral("holds")
                                                                                       : QStringLiteral("STOPPED: ") + c.value(QStringLiteral("stopped")).toString());
    }
    return out.join(QLatin1Char('\n'));
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "params"},
            {"description",
             QStringLiteral("The document's named parameters (层高 = 3.6, 柱距 = 8.4) and what they drive. op=list (default): every "
                            "parameter with its value, expression or driver and the objects it affects, and every link. op=define name= "
                            "value= | expr= (an expression of other parameters: \"层高 * 3\"; + - * / ^ %, min max sin cos sqrt if ...) "
                            "[note=] [remove=true]. op=set name= value= (or values={\"层高\": 4, ...}): everything reading them is worked "
                            "out again in order (parameters, links, construction history, kept constraints) as one undo step; the answer "
                            "names the objects changed. op=drive name= from= points=[[x, y], ...] (straight between the points, flat past "
                            "the ends): from drives name, made when missing. op=link id= expr= and one of modifier=\"m2.Degrees\" (modifiers op=list; on a cloner any value name cloners op=modes lists for its mode, \"Count\", \"CountX\", or an effector's \"e1.ScaleTo\"), "
                            "history=\"distance\" (get_object's made_by.history.values), slider=\"Name\" (a named slider of the node "
                            "graph; no id), transform=x|y|z|rotate|scale (x y z: its pivot's world coordinate; rotate: degrees about "
                            "axis= x|y|z of its own frame (the world's until the object is turned; positive turns counter-clockwise seen from the axis' tip) through pivot=[x,y,z], default its lowest box corner or a block instance's "
                            "insertion point; at= the value its place stands for now, default 0, scale 1). op=unlink link=\"L3\" (or "
                            "id= with the same key). A cycle is refused, naming the parameters in it. list is Read Only; the others need "
                            "Modeling, each one undo step.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"},
                                                         {"enum", QJsonArray{"list", "set", "define", "link", "unlink", "drive"}},
                                                         {"description", "What to do (default list)."}}},
                                      {"name", prop("string", QStringLiteral("The parameter (define, set, drive)."))},
                                      {"value", prop("number", QStringLiteral("define, set: its value."))},
                                      {"values", prop("object", QStringLiteral("set: several at once {\"层高\": 4, \"柱距\": 9}."))},
                                      {"expr", prop("string", QStringLiteral("define: an expression of other parameters; link: the expression the target follows."))},
                                      {"note", prop("string", QStringLiteral("define: a line about it."))},
                                      {"remove", prop("boolean", QStringLiteral("define: take the parameter away (refused while something reads it)."))},
                                      {"from", prop("string", QStringLiteral("drive: the driving parameter."))},
                                      {"points", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}}},
                                                             {"description", QStringLiteral("drive: the mapping curve [[driver value, driven value], ...], two or more.")}}},
                                      {"id", prop("integer", QStringLiteral("link, unlink: the object."))},
                                      {"modifier", prop("string", QStringLiteral("link: a modifier layer's number, \"m2.Degrees\"; a cloner's (card 62E): \"CountX\", \"e1.ScaleTo\"."))},
                                      {"history", prop("string", QStringLiteral("link: a construction-history value's key (\"distance\")."))},
                                      {"slider", prop("string", QStringLiteral("link: a named slider (or number) of the node graph."))},
                                      {"transform", prop("string", QStringLiteral("link: x, y, z, rotate or scale."))},
                                      {"axis", prop("string", QStringLiteral("link transform=rotate: x, y or z of the object's own frame (default z)."))},
                                      {"pivot", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}},
                                                            {"description", QStringLiteral("link transform: the pivot [x, y, z] in world coordinates.")}}},
                                      {"at", prop("number", QStringLiteral("link transform=rotate|scale: the value the object's place stands for now."))},
                                      {"link", prop("string", QStringLiteral("unlink: the link's id (\"L3\")."))}}}}}};
}

QJsonObject relationsProperties()
{
    return {{"op", QJsonObject{{"type", "string"},
                               {"enum", QJsonArray{"read", "keep", "release", "list_kept"}},
                               {"description", QStringLiteral("Card 62C: read (default) reads; keep makes a relation a constraint (ids=[A, B]: A follows B); "
                                                              "release takes one off (constraint= or id=); list_kept lists them, whether each holds and why "
                                                              "one stopped. keep and release need Modeling (one undo step).")}}},
            {"relation", prop("string", QStringLiteral("keep: contact (A's face on B's: mate), coaxial, follow (A moves with B), aim; default the "
                                                       "first contact relations reads, else coaxial, else follow."))},
            {"index", prop("integer", QStringLiteral("keep: which of several contacts (or coaxial pairs) relations lists (default 0)."))},
            {"face_a", prop("string", QStringLiteral("keep: A's face by name (list_faces), instead of the one read."))},
            {"face_b", prop("string", QStringLiteral("keep: B's face by name."))},
            {"point", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("keep relation=aim: the point A aims at (else B).")}}},
            {"axis", prop("string", QStringLiteral("keep relation=aim: A's frame axis that points, x (default), y or z."))},
            {"constraint", prop("string", QStringLiteral("release: the constraint's id (\"C2\"); or id= releases every one on that object."))}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name == u"relations") {
        const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("read"));
        if (op != u"keep" && op != u"release" && op != u"list_kept") return std::nullopt;
        QJsonObject req = a;
        req["cmd"] = QStringLiteral("constraints");
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("relations: ") + r.value(QStringLiteral("error")).toString(), true);
        return textResult(constraintsText(r));
    }
    if (name != u"params") return std::nullopt;
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("params");
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("params: ") + r.value(QStringLiteral("error")).toString(), true);
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    if (op == u"list") return textResult(listText(r));
    return textResult(changeText(r));
}

}  // namespace dnmcp::params
