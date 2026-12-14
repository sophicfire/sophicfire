// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71E: MCP's assets tool (McpAssets.h).
#include "core/PausedDomains.h"  // card PAUSEAI
#include "McpAssets.h"

#include <QJsonArray>
#include <QStringList>

namespace dnmcp::assets {

const char* const kInstructions =
    "\n\nAssets (card 71E): a library of things to place: objects and blocks (trees, benches, scale figures), node groups, "
    "styles (form languages, architecture styles), components (windows, doors, skylights), materials; built in, the user's "
    "own and this document's. assets op=find query=\"窗\" or \"tree\" finds them by name, tag or description in Chinese or "
    "English; op=place asset=<key> at=[x,y,z] seats it on the face below that point (on=<id>: on that object's nearest "
    "face): objects and blocks stand on the face, a component is placed in a wall or roof (the opening cut), a material or "
    "a style goes onto the object below, a node group becomes a node in the node editor. op=save ids=[...] name= name_zh= "
    "category= tags=[...] keeps the selection as an asset (to=user, or to=document).";

const char* const kExampleArguments = "{\"op\": \"place\", \"asset\": \"builtin:tree-round\", \"at\": [3000, 4000, 0]}";
const char* const kExampleNote =
    "A round-crowned tree (a block, 5 m) standing on whatever face is below (3000, 4000); the answer gives the new "
    "instance's id, the point and the face's normal. op=find query=\"树\" lists the trees first.";

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString line(const QJsonObject& a)
{
    QString s = a.value(QStringLiteral("key")).toString() + QStringLiteral("  ") + a.value(QStringLiteral("kind")).toString() + QStringLiteral("  ") +
                a.value(QStringLiteral("name")).toString();
    if (const QString zh = a.value(QStringLiteral("name_zh")).toString(); !zh.isEmpty()) s += QStringLiteral(" / ") + zh;
    s += QStringLiteral("  [") + a.value(QStringLiteral("category")).toString() + QStringLiteral("]");
    QStringList tags;
    for (const auto& t : a.value(QStringLiteral("tags")).toArray()) tags << t.toString();
    if (!tags.isEmpty()) s += QStringLiteral("  ") + tags.join(QStringLiteral(", "));
    return s;
}

QString xyz(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() != 3) return {};
    return QStringLiteral("%1, %2, %3").arg(a[0].toDouble(), 0, 'g', 7).arg(a[1].toDouble(), 0, 'g', 7).arg(a[2].toDouble(), 0, 'g', 7);
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "assets"},
            {"description",
             QStringLiteral("The asset library: objects and blocks (trees, benches, bollards, scale figures), node groups, styles (form "
                            "languages, architecture styles), components (windows, doors, skylights), materials; built in, the user's "
                            "own (saved in Sophicfire's settings) and this document's. op=list (kind=, source=builtin|user|document, "
                            "category=) lists them with the kinds; op=find query= finds them by name, tag, category or description in "
                            "Chinese or English (every word must match), best first, with descriptions. op=place asset=<key or id> "
                            "at=[x,y,z] seats it on the face below that point (nothing below: at the point, up), or on=<object id> on "
                            "that object's face nearest at (or its top): objects and blocks stand on the face (their bottom middle at "
                            "the point, their up along its normal; blocks share one definition), a component is placed in the wall "
                            "(facade) or roof (plan) below and the opening cut, a material colours the object below (and sets "
                            "material.* values for export), a style runs FormStyle / ArchStyle on it, a node group becomes a subnet "
                            "node in the node editor. op=save keeps objects (ids=[...] or the selection) as an asset: name=, name_zh=, "
                            "category=, tags=[...], description=, kind=object|block|material|style|node_group, to=user (default) or "
                            "document. op=rename asset=user:<id> name= (or name_zh=) renames one of the user's own assets; op=remove "
                            "asset=user:<id> takes one out of their library (files moved to a \"removed\" subfolder, not deleted; needs "
                            "Full). list and find only read; place, save and rename need the Modeling permission. Each change is one "
                            "undo step marked [AI].")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"list", "find", "place", "save", "rename", "remove"}}, {"description", "What to do (default list)."}}},
                                      {"query", prop("string", QStringLiteral("find: words in Chinese or English (\"窗\", \"tree\", \"wood bench\")."))},
                                      {"kind", prop("string", QStringLiteral("list / find: only this kind (object, block, node_group, style, component, material, pose%1). save: what to save as (default object).")
                                                                         .arg(dn::paused::assetKindDomain("pattern") ? QString() : QStringLiteral(", pattern")))},
                                      {"source", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"builtin", "user", "document"}}, {"description", "list / find: only from here."}}},
                                      {"category", prop("string", QStringLiteral("list: only this category. save: the category (English)."))},
                                      {"limit", prop("integer", QStringLiteral("list / find: at most this many (find: default 10)."))},
                                      {"asset", prop("string", QStringLiteral("place: the asset's key (\"builtin:tree-round\") or id."))},
                                      {"at", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", "place: [x, y, z] in model units; it is seated on the face below."}}},
                                      {"on", prop("integer", QStringLiteral("place: an object's id: on its face nearest `at` (or its top middle)."))},
                                      {"ids", QJsonObject{{"description", QStringLiteral("save: object ids (default: the selection).")},
                                                          {"anyOf", QJsonArray{QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}},
                                                                               QJsonObject{{"type", "string"}, {"enum", QJsonArray{"selected"}}}}}}},
                                      {"name", prop("string", QStringLiteral("save: its English name."))},
                                      {"name_zh", prop("string", QStringLiteral("save: its Chinese name."))},
                                      {"category_zh", prop("string", QStringLiteral("save: the category in Chinese."))},
                                      {"tags", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}, {"description", "save: words to find it by."}}},
                                      {"description", prop("string", QStringLiteral("save: what it is (English)."))},
                                      {"description_zh", prop("string", QStringLiteral("save: what it is (Chinese)."))},
                                      {"to", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"user", "document"}}, {"description", "save: your library (every model, default) or this document."}}},
                                      {"style", prop("string", QStringLiteral("save kind=style: the style's id."))},
                                      {"library", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"form", "arch"}}, {"description", "save kind=style: which library."}}},
                                      {"node", prop("integer", QStringLiteral("save kind=node_group: a subnet node's id in the node editor."))},
                                      {"colour", prop("string", QStringLiteral("save kind=material: #rrggbb (else the first object's colour)."))}}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"assets") return std::nullopt;
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("assets");
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("assets: ") + r.value(QStringLiteral("error")).toString(), true);
    QStringList out;
    if (op == u"list" || op == u"find") {
        const QJsonArray list = r.value(QStringLiteral("assets")).toArray();
        const int total = r.value(QStringLiteral("total")).toInt();
        out << (op == u"find" ? QStringLiteral("%1 found%2:").arg(total).arg(total > list.size() ? QStringLiteral(" (first %1)").arg(list.size()) : QString())
                              : QStringLiteral("%1 assets%2:").arg(total).arg(total > list.size() ? QStringLiteral(" (first %1)").arg(list.size()) : QString()));
        if (op == u"list") {
            QStringList kinds;
            for (const auto& kv : r.value(QStringLiteral("kinds")).toArray()) {
                const QJsonObject k = kv.toObject();
                if (dn::paused::assetKindDomain(k.value(QStringLiteral("kind")).toString().toStdString())) continue;  // card PAUSEAI
                kinds << QStringLiteral("%1 %2").arg(k.value(QStringLiteral("kind")).toString()).arg(k.value(QStringLiteral("count")).toInt()) +
                             (k.contains(QStringLiteral("comes_with")) ? QStringLiteral(" (comes with %1)").arg(k.value(QStringLiteral("comes_with")).toString()) : QString());
            }
            out << QStringLiteral("kinds: ") + kinds.join(QStringLiteral(", "));
        }
        for (const auto& v : list) {
            const QJsonObject o = v.toObject();
            if (dn::paused::assetKindDomain(o.value(QStringLiteral("kind")).toString().toStdString())) continue;  // card PAUSEAI: not offered
            out << line(o);
            if (op == u"find") {
                const QString d = o.value(QStringLiteral("description")).toString(), dz = o.value(QStringLiteral("description_zh")).toString();
                if (!d.isEmpty()) out << QStringLiteral("    ") + d;
                if (!dz.isEmpty()) out << QStringLiteral("    ") + dz;
                out << QStringLiteral("    placing: ") + o.value(QStringLiteral("placing")).toString();
            }
        }
        if (list.isEmpty()) out << (op == u"find" ? QStringLiteral("Nothing matches every word; try fewer words, or op=list.") : QStringLiteral("None."));
        else if (op == u"find") out << QStringLiteral("Place one: assets op=place asset=<key> at=[x,y,z].");
        for (const auto& p : r.value(QStringLiteral("problems")).toArray()) out << QStringLiteral("not read: ") + p.toString();
        return textResult(out.join(QLatin1Char('\n')));
    }
    if (op == u"place") {
        out << r.value(QStringLiteral("said")).toString();
        if (r.contains(QStringLiteral("node"))) out << QStringLiteral("node: %1 (nodes op=list shows it)").arg(r.value(QStringLiteral("node")).toInteger());
        if (r.contains(QStringLiteral("command")))
            out << QStringLiteral("running: %1 on object %2 (get_state shows it; it may take several steps)")
                       .arg(r.value(QStringLiteral("command")).toString())
                       .arg(r.value(QStringLiteral("host")).toInteger());
        QStringList ids;
        for (const auto& v : r.value(QStringLiteral("ids")).toArray()) ids << QString::number(v.toInteger());
        if (!ids.isEmpty() && !r.contains(QStringLiteral("command"))) out << QStringLiteral("ids: ") + ids.join(QStringLiteral(", "));
        if (r.contains(QStringLiteral("point")))
            out << QStringLiteral("at: %1  normal: %2  on object: %3")
                       .arg(xyz(r.value(QStringLiteral("point"))), xyz(r.value(QStringLiteral("normal"))))
                       .arg(r.value(QStringLiteral("host")).toInteger() ? QString::number(r.value(QStringLiteral("host")).toInteger()) : QStringLiteral("none (on nothing)"));
        return textResult(out.join(QLatin1Char('\n')));
    }
    out << r.value(QStringLiteral("said")).toString();
    if (r.contains(QStringLiteral("asset"))) out << line(r.value(QStringLiteral("asset")).toObject());
    return textResult(out.join(QLatin1Char('\n')));
}

}  // namespace dnmcp::assets
