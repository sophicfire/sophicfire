// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34C (docs/commands/ai_freeform.md): MCP's `intent` tool, the SubD ops (see McpIntentSubD.h). The answers are
// English, for the AI client (as the bridge's other answers).
#include "McpIntentSubD.h"

#include <algorithm>

#include <QHash>
#include <QJsonDocument>
#include <QRegularExpression>

namespace dnmcp {
namespace {

struct SubDOp {
    const char* name;
    QStringList args;
    const char* what;
    const char* example;
    const char* exampleNote;
    const char* byHand;  // how the same is done with commands, for the answer
};

// The examples run on 'SubDBox -3000,-3000,0 3000,3000,0 4000' (id 1: 2 x 2 x 2 faces) made first.
const std::vector<SubDOp>& ops()
{
    static const std::vector<SubDOp> o = {
        {"thicken", {"id", "thickness", "side", "group", "faces", "where", "symmetry", "inset"},
         "A SubD made a shell of an even wall (no group: the whole SubD, offset on its smooth surface and joined; a closed one "
         "is hollow; side=in by default, the outside stays), or only a group of faces thickened (side=out by default: the region "
         "grows outward as one layer, the new surface fitted the thickness off the old one and its rim creased; the other faces "
         "stay). The answer gives the wall measured on the smooth surfaces (min, max, mean).",
         R"({"op": "thicken", "id": 1, "thickness": 300})",
         "SubD 1 made a hollow shell 300 thick, the wall grown inward (side=out grows it outward); the answer says the wall measured.",
         "OffsetSubD Solid=Yes (offsets the smooth surface; the original stays)"},
        {"smooth", {"id", "group", "faces", "where", "rounds"},
         "Softens a group of faces (or the whole SubD): the creases on their edges taken off and their inner points relaxed "
         "(rounds, default 4); the group's rim stays.",
         R"({"op": "smooth", "id": 1, "where": {"normal": [0, 0, 1]}})",
         "The top faces of SubD 1 smoothed.",
         "RemoveCrease, SubDRelax"},
        {"crease",
         {"id", "edges", "where", "group_border", "on", "bevel"},
         "Hard edges on a SubD: edges made creases (on=false: smooth again), picked by index, by a condition (where: e.g. "
         "{\"z\": 0} the edges on the ground, {\"z\": 0, \"outline\": true} only the footprint's outer rim, {\"loop\": 12} the loop through "
         "edge 12) or round a face group (group_border); "
         "bevel=width bevels them first so the hard line has a soft band either side. Says how many edges are hard, smooth, open.",
         R"({"op": "crease", "id": 1, "where": {"z": 0, "boundary": false}, "bevel": 200})",
         "The edges of SubD 1 lying on z 0 bevelled 200 wide and the bevel's sides creased: a crisp foot.",
         "select_parts edges then Crease (Bevel first for the band)"},
        {"subd_from_blocks", {"blocks", "segments", "name", "fill"},
         "A SubD cage built from a few overlapping blocks, boxes {\"min\": [x, y, z], \"max\": [x, y, z]} and cylinders "
         "{\"cylinder\": {\"start\", \"end\", \"radius\"}} along x, y or z: the outside of their union as four-sided faces "
         "(each block's sides cut into segments, default 2), smoothed. The rule (card 59E-1): the smooth surface spans the "
         "blocks' overall box (it reaches their outermost face each way: one block's size exactly) and never lies past the "
         "blocks (a concave corner is pulled back in); edges and corners are rounded inside them, lower blocks' tops a little "
         "below theirs (more segments hug them closer). fill=false leaves it unstretched: rounder and smaller (one block with "
         "segments=1 about 84 % of it each way). Name its parts afterwards with name_object faces=[...].",
         R"({"op": "subd_from_blocks", "blocks": [{"min": [-3000, -3000, 0], "max": [3000, 3000, 4000]}, {"min": [3000, -1000, 2000], "max": [7000, 1000, 4000]}, {"cylinder": {"start": [0, 0, 4000], "end": [0, 0, 6000], "radius": 1500}}], "segments": 2})",
         "A smooth body from a box, a wing out along +x and a round top.",
         "SubDBox, ExtrudeSubD ... (no command makes the union of blocks)"},
        {"grow", {"id", "group", "faces", "where", "path", "curve", "length", "steps", "scale", "twist", "symmetry", "inset"},
         "A region of faces grown out along a path (points, or a curve's id; or length= straight out) in steps, turning with it, "
         "scaled to scale= at the end and twisted by twist= degrees: a limb, a handle, a spout.",
         R"({"op": "grow", "id": 1, "where": {"normal": [1, 0, 0], "box": {"min": [0, -3000, 2000], "max": [3000, 3000, 4000]}}, "path": [[3000, 0, 3000], [6000, 0, 3500], [8000, 0, 5000]], "scale": 0.5})",
         "The two upper faces on +x of SubD 1 grown along a rising path, narrowing to half.",
         "ExtrudeSubD Direction=Free step by step, then Rotate / Scale the picked faces"},
        {"socket", {"id", "group", "faces", "where", "wall", "depth", "through"},
         "A cup / socket / opening in end faces, in one step (card 39J2): each region's rim inset by wall= (the cup's wall), the "
         "inside pushed in depth= (ExtrudeSubD Inset=wall -depth); several ends at once make several sockets. through=true "
         "takes the floor out too (a hole in the surface: an open rim); wall=0 takes the end faces out (the end left open, no "
         "wall). The answer counts the openings after it (as check openings does). Make the mouth about a tenth wider than "
         "what goes in it, then check clearance.",
         R"({"op": "socket", "id": 1, "where": {"normal": [0, 0, 1]}, "wall": 400, "depth": 2000})",
         "The top of SubD 1 made a socket: its rim inset 400, the inside pushed down 2000 (a cup with a wall 400 thick).",
         "select_parts faces (the ends), ExtrudeSubD Inset=WALL -DEPTH"},
        {"bridge", {"id", "from", "to", "segments"},
         "Two face groups of one SubD (a group's name, a list of faces or a condition each) taken out and their openings joined "
         "by a tube of faces (segments rows, default 2): a handle between two places, a hole through.",
         R"({"op": "bridge", "id": 1, "from": {"normal": [1, 0, 0], "box": {"min": [0, -1, 2000], "max": [3000, 3000, 4000]}}, "to": {"normal": [-1, 0, 0], "box": {"min": [-3000, -1, 2000], "max": [0, 3000, 4000]}}, "segments": 3})",
         "A tunnel through SubD 1 from an upper +x face to the -x face across.",
         "select_parts faces (both), Bridge"},
    };
    return o;
}

const SubDOp* opNamed(const QString& n)
{
    for (const SubDOp& o : ops())
        if (n == QLatin1String(o.name)) return &o;
    return nullptr;
}

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}

QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

}  // namespace

QStringList subdIntentOps()
{
    QStringList out;
    for (const SubDOp& o : ops()) out << QLatin1String(o.name);
    return out;
}

QJsonObject subdIntentProperties()
{
    QJsonObject point{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}};
    QJsonObject where{{"type", "object"},
                      {"description", QStringLiteral("SubD ops: faces (or edges for crease) by a condition, as select_parts' where: "
                                                     "{\"z\": 0}, {\"boundary\": true}, {\"loop\": 12}, {\"ring\": 12}, {\"normal\": [1, 0, 0], \"angle\": 30}, "
                                                     "{\"box\": {\"min\": [...], \"max\": [...]}}, {\"group\": \"handle\"}, {\"side\": \"+x\"} ... (ANDed).")}};
    QJsonObject groupOrFaces{{"description", QStringLiteral("bridge: a face group's name, a list of face indices or a condition (where).")},
                             {"anyOf", QJsonArray{QJsonObject{{"type", "string"}}, QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}}, QJsonObject{{"type", "object"}}}}};
    QJsonObject from = groupOrFaces, to = groupOrFaces;
    from["description"] = QStringLiteral("bridge: the first region: a face group's name, face indices or a condition.");
    to["description"] = QStringLiteral("bridge: the second region, the same way.");
    QJsonObject path{{"type", "array"}, {"items", point}, {"description", QStringLiteral("grow: the path's points (the first is moved to the region's middle).")}};
    QJsonObject cyl{{"type", "object"}, {"properties", QJsonObject{{"start", point}, {"end", point}, {"radius", QJsonObject{{"type", "number"}}}}}};
    QJsonObject block{{"type", "object"},
                      {"description", QStringLiteral("A box {\"min\": [x, y, z], \"max\": [x, y, z]} or {\"cylinder\": {\"start\", \"end\", \"radius\"}} (axis along x, y or z).")},
                      {"properties", QJsonObject{{"min", point}, {"max", point}, {"cylinder", cyl}}}};
    QJsonObject symmetry{{"description", QStringLiteral("thicken, grow: also say whether the SubD is symmetric across this plane afterwards: \"x\", \"y\", \"z\" or {\"origin\", \"normal\"}.")},
                         {"anyOf", QJsonArray{QJsonObject{{"type", "string"}}, QJsonObject{{"type", "object"}}}}};
    return {
        {"thickness", prop("number", QStringLiteral("thicken: the wall's thickness."))},
        {"side", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"in", "out"}}, {"description", QStringLiteral("thicken: which way the wall grows. The whole SubD: in by default (the outside stays). A group / faces / where: out by default (a layer added on top of the region); in presses it in.")}}},
        {"group", prop("string", QStringLiteral("SubD ops: a face group's name (name_object faces=[...] name=...): the faces worked on."))},
        {"faces", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("SubD ops: face indices (list_faces).")}}},
        {"where", where},
        {"symmetry", symmetry},
        {"rounds", prop("integer", QStringLiteral("smooth: relaxing rounds (default 4)."))},
        {"edges", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("crease: edge indices (list_edges).")}}},
        {"group_border", prop("string", QStringLiteral("crease: the edges round this face group."))},
        {"on", prop("boolean", QStringLiteral("crease: true (default) hard, false smooth again."))},
        {"bevel", prop("number", QStringLiteral("crease: bevel the edges this wide first and crease the bevel's sides."))},
        {"blocks", QJsonObject{{"type", "array"}, {"items", block}, {"description", QStringLiteral("subd_from_blocks: the blocks (overlapping).")}}},
        {"segments", prop("integer", QStringLiteral("subd_from_blocks: pieces each block side is cut into (default 2); bridge: rows of faces (default 2)."))},
        {"name", prop("string", QStringLiteral("subd_from_blocks: the new SubD's name."))},
        {"fill", prop("boolean", QStringLiteral("subd_from_blocks: stretch the smooth surface to span the blocks' box (default true; false: unstretched, inside them, about 84 % of one block's size with segments=1)."))},
        {"path", path},
        {"curve", prop("integer", QStringLiteral("grow: a curve's id to grow along."))},
        {"length", prop("number", QStringLiteral("grow: straight out along the region's normal this far."))},
        {"steps", prop("integer", QStringLiteral("grow: steps along the path (default 6 straight, else up to 16)."))},
        {"scale", prop("number", QStringLiteral("grow: the region's size at the end (1 the same, 0.5 half)."))},
        {"twist", prop("number", QStringLiteral("grow: degrees turned about the path over the whole length."))},
        {"from", from},
        {"to", to},
        {"wall", prop("number", QStringLiteral("socket: the cup's wall, the rim inset this much (default: a fifth of the faces' side; 0 leaves the end open)."))},
        {"depth", prop("number", QStringLiteral("socket: how deep the socket goes."))},
        {"through", prop("boolean", QStringLiteral("socket: take the floor out too (a hole in the surface, an open rim); default false."))},
        {"inset", prop("number", QStringLiteral("thicken (side=in), grow (inward): the rim inset first this much (default: a fifth of the faces' side when it goes in; 0 none, warned)."))},
    };
}

const char* const kSubDIntentInstructions =
    "\n\nSubD (organic) work: pick parts by a condition instead of working out indices: select_parts id=1 kind=edges "
    "where={\"z\": 0} (the edges on the ground), where={\"loop\": 12} / {\"ring\": 12} (a whole loop or ring from one edge), "
    "{\"boundary\": true}, {\"normal\": [1, 0, 0]}, {\"box\": ...}, {\"group\": \"handle\"}; mirror=\"x\" adds the mirror "
    "partners (about the object's own middle); list_faces / list_edges / list_vertices take the same where (extraordinary points: list_vertices "
    "where={\"extraordinary\": true}). Name face groups with name_object id=1 faces=[...] name=\"handle\" (they follow "
    "edits and are saved). Symmetry Axis=X keeps edits mirrored (ExtrudeSubD, Crease, Move ... then say whether the "
    "result is symmetric). intent op=subd_from_blocks builds a cage from boxes and cylinders; op=thicken (whole: an even "
    "wall; group=: that region only), smooth, crease (where / group_border, bevel=), grow (a region along a path), bridge "
    "(two groups joined by a tube), socket (a cup in end faces: wall=, depth=, through=): one undo step each, with the wall and "
    "sizes measured on the smooth surface.";

QString subdSocketHintForQuery(const QString& query)
{
    // Card 39J2: cup / socket / opening words find the socket method (ExtrudeSubD pushed in, intent op=socket).
    const QString q = query.toLower();
    static const QStringList words = {QStringLiteral("cup"), QStringLiteral("cups"), QStringLiteral("socket"), QStringLiteral("sockets"),
                                      QStringLiteral("opening"), QStringLiteral("openings"), QStringLiteral("mouth"), QStringLiteral("recess"),
                                      QStringLiteral("hollow end"), QStringLiteral("open end")};
    static const QStringList han = {QString::fromUtf8("杯口"), QString::fromUtf8("套口"), QString::fromUtf8("开口"), QString::fromUtf8("杯"),
                                    QString::fromUtf8("球窝"), QString::fromUtf8("窝"), QString::fromUtf8("凹口")};
    bool hit = false;
    for (const QString& w : q.split(QRegularExpression(QStringLiteral("[^a-z\u4e00-\u9fff]+")), Qt::SkipEmptyParts))
        hit = hit || words.contains(w);
    for (const QString& w : han) hit = hit || q.contains(w);
    for (const QString& w : words)
        if (w.contains(QLatin1Char(' '))) hit = hit || q.contains(w);
    if (!hit) return {};
    return QStringLiteral(
        "A cup, socket or opening in a SubD's end (card 39H2 / 39J2): pick the end faces, inset the rim by the wall and push the inside in:\n"
        "- intent op=socket in one step, e.g. {\"op\": \"socket\", \"id\": 1, \"where\": {\"normal\": [1, 0, 0], \"box\": {...}}, \"wall\": 2, \"depth\": 8} "
        "(several ends at once: several sockets; through=true takes the floor out too: a hole in the surface; wall=0 leaves the end open).\n"
        "- by hand: select_parts id=1 kind=faces where=... then ExtrudeSubD Inset=2 -8 (a negative distance pushes in; Inset= is the wall).\n"
        "- then count them: check ids=[1] (openings: open rims and recess mouths), and check clearance against what sits in it.\n\n");
}

QJsonArray subdIntentOpsDescribed()
{
    QJsonArray out;
    for (const SubDOp& o : ops())
        out.append(QJsonObject{{"op", QLatin1String(o.name)},
                               {"arguments", QJsonArray::fromStringList(o.args)},
                               {"what", QString::fromUtf8(o.what)},
                               {"example", QJsonObject{{"arguments", QJsonDocument::fromJson(o.example).object()}, {"what_it_does", QString::fromUtf8(o.exampleNote)}}}});
    return out;
}

QJsonObject subdIntentCall(const IntentHost& host, const QJsonObject& a)
{
    const QString name = a.value(QStringLiteral("op")).toString();
    const SubDOp* o = opNamed(name);
    if (!o) return textResult(QStringLiteral("error: intent has no SubD op '%1' (%2). Nothing was done.").arg(name, subdIntentOps().join(QStringLiteral(", "))), true);
    QStringList unknown;
    for (auto it = a.begin(); it != a.end(); ++it)
        if (it.key() != u"op" && it.key() != u"dry_run" && !o->args.contains(it.key())) unknown << it.key();
    if (!unknown.isEmpty())
        return textResult(QStringLiteral("error: intent op=%1 does not know %2 (its arguments: %3, dry_run; describe_tool name=intent op=%1 shows them with an example). Nothing was done.")
                              .arg(name, unknown.join(QStringLiteral(", ")), o->args.join(QStringLiteral(", "))),
                          true);
    if (name != u"subd_from_blocks" && !a.contains(QStringLiteral("id")))
        return textResult(QStringLiteral("error: intent op=%1 needs id= (the SubD's id or name). Nothing was done.").arg(name), true);
    const bool dry = a.value(QStringLiteral("dry_run")).toBool(false);
    const QString label = QStringLiteral("intent %1").arg(name);
    auto sceneNow = [&] {
        QHash<qint64, QJsonObject> rows;
        for (const auto& v : host.ask({{"cmd", "scene"}, {"stamps", true}}).value(QStringLiteral("objects")).toArray()) {
            const QJsonObject r = v.toObject();
            rows.insert(qint64(r.value(QStringLiteral("id")).toDouble()), r);
        }
        return rows;
    };
    const QJsonObject begun = host.ask({{"cmd", "plan"}, {"action", "begin"}, {"mode", dry ? "dry_run" : "run"}, {"steps", 1},
                                        {"summary", QString()}, {"label", label}});
    if (!begun.value(QStringLiteral("ok")).toBool()) return textResult(begun.value(QStringLiteral("error")).toString(QStringLiteral("refused")), true);
    const QHash<qint64, QJsonObject> before = sceneNow();
    QJsonObject req = a;
    req.remove(QStringLiteral("dry_run"));
    req["cmd"] = QStringLiteral("subd");
    const QJsonObject r = host.ask(req);
    const bool ok = r.value(QStringLiteral("ok")).toBool();
    const QString error = r.value(QStringLiteral("error")).toString(QStringLiteral("refused"));
    const QHash<qint64, QJsonObject> after = sceneNow();
    QStringList objects;
    for (auto it = after.begin(); it != after.end(); ++it) {
        const auto was = before.constFind(it.key());
        QStringList size;
        for (const auto& v : it->value(QStringLiteral("size")).toArray()) size << QString::number(v.toDouble(), 'g', 6);
        const QString line = QStringLiteral("id %1 %2 %3").arg(it.key()).arg(it->value(QStringLiteral("kind")).toString(), size.join(QStringLiteral(" x ")));
        if (was == before.cend()) objects << QStringLiteral("new: ") + line;
        else if (was->value(QStringLiteral("stamp")) != it->value(QStringLiteral("stamp"))) objects << QStringLiteral("changed: ") + line;
    }
    for (auto it = before.begin(); it != before.end(); ++it)
        if (!after.contains(it.key())) objects << QStringLiteral("removed: id %1 %2").arg(it.key()).arg(it->value(QStringLiteral("kind")).toString());
    const QJsonObject ended = host.ask({{"cmd", "plan"}, {"action", "end"}, {"keep", ok && !dry}, {"steps", 1}, {"summary", label},
                                        {"note", ok ? QString() : QStringLiteral("%1 failed: %2").arg(label, error)}});
    QStringList out;
    if (!ok) {
        out << QStringLiteral("error: intent %1: %2").arg(name, error) << QStringLiteral("Nothing was done: the model is as it was.");
        return textResult(out.join(QLatin1Char('\n')), true);
    }
    if (dry)
        out << QStringLiteral("dry run: intent %1 works; done on a copy, the model, the window and the undo history are as they were (ids a run makes next are the ones shown):").arg(name);
    else
        out << QStringLiteral("intent %1 done as one undo step (%2); undo once takes it back.").arg(name, ended.value(QStringLiteral("undo")).toString(QStringLiteral("[AI] ") + label));
    out << QStringLiteral("result:");
    for (const auto& v : r.value(QStringLiteral("result")).toArray()) out << QStringLiteral("  ") + v.toString();
    out << QStringLiteral("objects:");
    if (objects.isEmpty()) out << QStringLiteral("  none new, changed or removed");
    for (const QString& l : objects) out << QStringLiteral("  ") + l;
    out << QStringLiteral("by hand: %1.").arg(QString::fromUtf8(o->byHand));
    return textResult(out.join(QLatin1Char('\n')));
}

}  // namespace dnmcp
