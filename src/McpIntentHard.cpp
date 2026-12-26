// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34D (docs/commands/ai_freeform.md, 硬表面): MCP's `intent` tool, the hard-surface ops (see McpIntentHard.h). The run
// skeleton (one plan, steps as the client would call them, the answer's objects and commands) is the one of
// McpIntentFreeform.cpp (34B). The answers are English, for the AI client.
#include "McpIntentHard.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <optional>

#include <QElapsedTimer>
#include <QHash>
#include <QJsonDocument>
#include <QRegularExpression>

namespace dnmcp::hard {
namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}

QString textOf(const QJsonObject& result)
{
    return result.value(QStringLiteral("content")).toArray().at(0).toObject().value(QStringLiteral("text")).toString();
}

QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

QString compact(const QJsonValue& v)
{
    if (v.isObject()) return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    if (v.isArray()) return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    return QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact)).mid(1).chopped(1);
}

// A number as typed on the command line: up to 6 decimals, no trailing zeros.
QString num(double v)
{
    if (std::abs(v) < 5e-7) return QStringLiteral("0");
    QString s = QString::number(v, 'f', 6);
    while (s.endsWith(QLatin1Char('0'))) s.chop(1);
    if (s.endsWith(QLatin1Char('.'))) s.chop(1);
    return s;
}
// A number in an answer: 4 significant digits (whole numbers as they are).
QString shown(double v) { return std::abs(v) >= 1000 ? QString::number(std::round(v), 'f', 0) : QString::number(v, 'g', 4); }


// ------------------------------------------------------------------------------------------------- the run
class Run {
public:
    Run(const IntentHost& h) : m_h(h) {}

    QString error;
    QStringList commands, results, notes;
    QList<qint64> made, removed;
    QStringList said;  // the history lines the last step added (the commands' own messages)
    bool waiting = false;
    QString waitingFor;

    bool ok() const { return error.isEmpty(); }
    bool fail(const QString& why)
    {
        if (error.isEmpty()) error = why;
        return false;
    }

    QJsonObject ask(const QJsonObject& req) { return m_h.ask(req); }
    // A read-only tool called on the side (check), not a step of the intent.
    QJsonObject tool(const QString& name, const QJsonObject& args) { return m_h.call(name, args); }
    QHash<qint64, QJsonObject> scene()
    {
        QHash<qint64, QJsonObject> rows;
        for (const auto& v : ask({{"cmd", "scene"}}).value(QStringLiteral("objects")).toArray()) {
            const QJsonObject o = v.toObject();
            rows.insert(qint64(o.value(QStringLiteral("id")).toDouble()), o);
        }
        return rows;
    }
    // get_object's details of these objects, by id.
    QHash<qint64, QJsonObject> details(const QList<qint64>& ids)
    {
        QJsonArray a;
        for (qint64 i : ids) a.append(i);
        QHash<qint64, QJsonObject> out;
        for (const auto& v : ask({{"cmd", "object"}, {"ids", a}}).value(QStringLiteral("objects")).toArray()) {
            const QJsonObject o = v.toObject();
            out.insert(qint64(o.value(QStringLiteral("id")).toDouble()), o);
        }
        return out;
    }

    bool select(const QList<qint64>& ids)
    {
        QJsonArray a;
        for (qint64 i : ids) a.append(i);
        return step(QStringLiteral("select"), {{"ids", a}, {"mode", "set"}}, QStringLiteral("select ids=%1").arg(compact(a)), true);
    }
    bool run(const QString& line, bool waits = false)
    {
        return step(QStringLiteral("run_command"), {{"command", line}}, QStringLiteral("run_command \"%1\"").arg(line), waits);
    }
    bool give(const QJsonObject& input, bool waits = true)
    {
        QStringList s;
        for (auto it = input.begin(); it != input.end(); ++it) s << it.key() + QLatin1Char('=') + compact(it.value());
        return step(QStringLiteral("send_input"), input, QStringLiteral("send_input ") + s.join(QLatin1Char(' ')), waits);
    }
    // Card 37B: parts of a solid picked before a command (select_parts).
    bool pickParts(qint64 id, const char* kind, const QList<int>& idx, bool add = false)
    {
        QJsonArray a;
        for (int i : idx) a.append(i);
        QJsonObject args{{"id", id}, {kind, a}};
        if (add) args["mode"] = QStringLiteral("add");
        return step(QStringLiteral("select_parts"), args,
                    QStringLiteral("select_parts id=%1 %2=%3%4").arg(id).arg(QLatin1String(kind), compact(a), add ? QStringLiteral(" mode=add") : QString()), false);
    }
    bool finish()
    {
        if (!ok()) return false;
        if (!waiting) return true;
        return give({{"key", "Enter"}}, false);
    }
    // The number after `label` in the last step's messages (the last one said), e.g. "Maximum deviation 0.012 mm".
    std::optional<double> saidNumber(const QString& label) const
    {
        const QRegularExpression re(QRegularExpression::escape(label) + QStringLiteral("\\s*([-+0-9.eE]+)"));
        for (int i = said.size() - 1; i >= 0; --i)
            if (auto m = re.match(said[i]); m.hasMatch()) return m.captured(1).toDouble();
        return std::nullopt;
    }
    // The last step's message that starts like this (or contains it).
    QString saidLine(const QString& has) const
    {
        for (int i = said.size() - 1; i >= 0; --i)
            if (said[i].contains(has)) return said[i];
        return {};
    }

private:
    bool step(const QString& tool, const QJsonObject& args, const QString& shownLine, bool waits)
    {
        if (!ok()) return false;
        commands << shownLine;
        const QJsonObject r = m_h.call(tool, args);
        const QString t = textOf(r);
        const QStringList before = said;  // what the command said at the last step (why a later Enter cancels it)
        made.clear(), removed.clear(), said.clear();
        static const QRegularExpression newRe(QStringLiteral("^new: id (\\d+)")), goneRe(QStringLiteral("^removed: id (\\d+)"));
        waiting = false;
        bool inHistory = false;
        for (const QString& line : t.split(QLatin1Char('\n'))) {
            if (inHistory) {
                if (!line.trimmed().isEmpty()) said << line.trimmed();
                continue;
            }
            if (line == u"history:") inHistory = true;
            if (auto m = newRe.match(line); m.hasMatch()) made << m.captured(1).toLongLong();
            if (auto m = goneRe.match(line); m.hasMatch()) removed << m.captured(1).toLongLong();
            if (line.startsWith(QStringLiteral("running: ")) && line != u"running: (none)") waiting = true, waitingFor = line.mid(9);
            if (line.startsWith(QStringLiteral("prompt: ")) && waiting) waitingFor += QStringLiteral(" (") + line.mid(8) + QLatin1Char(')');
        }
        if (r.value(QStringLiteral("isError")).toBool() || t.startsWith(QStringLiteral("error:"))) {
            QString why = t.section(QLatin1Char('\n'), 0, 0);
            if (why.startsWith(QStringLiteral("error:"))) why = why.mid(6).trimmed();
            QStringList told;
            for (const QString& l : before + said)
                if (!l.startsWith(QStringLiteral("Command:")) && !l.startsWith(QStringLiteral("  typed"))) told << l;
            if (!told.isEmpty()) why += QStringLiteral(" (it said: %1)").arg(told.join(QStringLiteral(" / ")));
            return fail(QStringLiteral("%1: %2").arg(shownLine, why));
        }
        if (waiting && !waits) return fail(QStringLiteral("%1: %2 was left waiting").arg(shownLine, waitingFor));
        return true;
    }
    const IntentHost& m_h;
};

// ------------------------------------------------------------------------------------------------- arguments
std::optional<qint64> resolveOne(Run& c, const QJsonValue& v, const QString& what)
{
    if (v.isDouble()) {
        // Card 37E: an id that is not there is said first (a dry run failed late with "No surfaces selected").
        const qint64 id = qint64(v.toDouble());
        const QJsonArray objs = c.ask({{"cmd", "object"}, {"ids", QJsonArray{id}}}).value(QStringLiteral("objects")).toArray();
        if (!objs.isEmpty() && objs.at(0).toObject().contains(QStringLiteral("error"))) {
            c.fail(QStringLiteral("%1: there is no object %2 (get_scene lists the ids)").arg(what).arg(id));
            return std::nullopt;
        }
        return id;
    }
    if (v.isString()) {
        const QJsonArray rows = c.ask({{"cmd", "find_objects"}, {"name", v.toString()}, {"exact", true}}).value(QStringLiteral("objects")).toArray();
        if (rows.size() == 1) return qint64(rows.at(0).toObject().value(QStringLiteral("id")).toDouble());
        c.fail(rows.isEmpty() ? QStringLiteral("%1: no object is named \"%2\" (find_objects finds names)").arg(what, v.toString())
                              : QStringLiteral("%1: %2 objects are named \"%3\"; give the id").arg(what).arg(rows.size()).arg(v.toString()));
        return std::nullopt;
    }
    c.fail(QStringLiteral("%1: give an object's id (get_scene) or its name").arg(what));
    return std::nullopt;
}

QList<qint64> resolveList(Run& c, const QJsonValue& v, const QString& what)
{
    QList<qint64> out;
    const QJsonArray list = v.isArray() ? v.toArray() : QJsonArray{v};
    for (const auto& x : list) {
        auto id = resolveOne(c, x, what);
        if (!id) return {};
        if (!out.contains(*id)) out << *id;
    }
    return out;
}

// The objects of id= / ids=.
QList<qint64> resolveIds(Run& c, const QJsonObject& a)
{
    QJsonArray list;
    if (a.contains(QStringLiteral("id"))) list.append(a.value(QStringLiteral("id")));
    const QJsonValue ids = a.value(QStringLiteral("ids"));
    if (ids.isArray())
        for (const auto& v : ids.toArray()) list.append(v);
    else if (!ids.isUndefined())
        list.append(ids);
    if (list.isEmpty()) {
        c.fail(QStringLiteral("give the objects: id=3, or ids=[3, 4] (ids or names)"));
        return {};
    }
    return resolveList(c, list, QStringLiteral("ids"));
}

// ------------------------------------------------------------------------------------------------- shared
// The finish words the commands take: None, Fillet, Chamfer, Blend (blend: G2).
QString finishWord(const QJsonValue& v, bool noneAllowed, QString& refused)
{
    const QString s = v.toString().trimmed().toLower();
    if (s.isEmpty() || s == u"none" || s == u"sharp") {
        if (noneAllowed) return QStringLiteral("None");
        refused = QStringLiteral("finish is fillet, chamfer or blend");
        return {};
    }
    if (s == u"fillet" || s == u"round" || s == u"g1") return QStringLiteral("Fillet");
    if (s == u"chamfer" || s == u"bevel") return QStringLiteral("Chamfer");
    if (s == u"blend" || s == u"g2" || s == u"curvature") return QStringLiteral("Blend");
    refused = QStringLiteral("finish is none, fillet (round, G1), chamfer or blend (curvature-continuous, G2), not \"%1\"").arg(v.toString());
    return {};
}

double numberArg(const QJsonObject& a, const char* name, double fallback) { return a.value(QLatin1String(name)).toDouble(fallback); }

// What the last command said, its own lines (not the echo of the command, nor the typed inputs).
QStringList saidLines(const Run& c)
{
    QStringList out;
    for (const QString& l : c.said)
        if (!l.startsWith(QStringLiteral("Command:")) && !l.startsWith(QStringLiteral("  typed")) && !l.startsWith(QStringLiteral("Preview:"))) out << l;
    return out;
}

// The command's message as results, split at its sentences' "Lips:", "Rounding" ... for reading.
void relay(Run& c, const QString& name)
{
    for (const QString& l : saidLines(c)) {
        if (l.trimmed().isEmpty() || l == name) continue;
        QString t = l;
        for (const char* k : {" Lips:", " Floor:", " Rim:", " Rounding (", " Chamfer (", " Seams:", " Kernel:", " Note:"})
            t.replace(QString::fromLatin1(k), QStringLiteral("\n") + QString::fromLatin1(k).trimmed());
        for (const QString& part : t.split(QLatin1Char('\n')))
            if (!part.trimmed().isEmpty()) c.results << part.trimmed();
    }
}

void solidLine(Run& c, qint64 id, const QString& what)
{
    const QJsonObject d = c.details({id}).value(id);
    if (d.isEmpty()) return;
    QString line = QStringLiteral("%1: id %2").arg(what).arg(id);
    if (d.contains(QStringLiteral("closed"))) line += d.value(QStringLiteral("closed")).toBool() ? QStringLiteral(", closed") : QStringLiteral(", OPEN");
    if (d.contains(QStringLiteral("volume"))) line += QStringLiteral(", volume %1").arg(shown(d.value(QStringLiteral("volume")).toDouble()));
    if (d.contains(QStringLiteral("faces"))) line += QStringLiteral(", %1 faces").arg(d.value(QStringLiteral("faces")).toInt());
    c.results << line;
}

// ------------------------------------------------------------------------------------------------- groove
void opGroove(Run& c, const QJsonObject& a)
{
    const auto id = resolveOne(c, a.value(QStringLiteral("id")), QStringLiteral("id"));
    if (!id) return;
    if (!a.contains(QStringLiteral("curve"))) {
        c.fail(QStringLiteral("give curve= the curve on the solid the groove runs along (an id or name, or a list)"));
        return;
    }
    const QList<qint64> curves = resolveList(c, a.value(QStringLiteral("curve")), QStringLiteral("curve"));
    if (curves.isEmpty()) return;
    const double w = numberArg(a, "width", 0), d = numberArg(a, "depth", 0);
    if (!(w > 0) || !(d > 0)) {
        c.fail(QStringLiteral("give the groove's width= and depth= (both more than 0)"));
        return;
    }
    QString refused;
    const QString finish = finishWord(a.value(QStringLiteral("finish")), true, refused);
    if (finish.isEmpty()) {
        c.fail(refused);
        return;
    }
    const double size = numberArg(a, "finish_size", 0), floorR = numberArg(a, "floor_radius", 0);
    if (finish != u"None" && !(size > 0)) {
        c.fail(QStringLiteral("finish=%1 needs finish_size= (the lips' radius, chamfer or blend width)").arg(finish.toLower()));
        return;
    }
    // Card 35L-B: what cannot fit in the groove is refused before anything is cut, with a value that works.
    if (floorR > 0 && 2 * floorR > w) {
        c.fail(QStringLiteral("a floor_radius of %1 does not fit a groove %2 wide (the floor's two rounds meet at %3): give floor_radius at most %3")
                   .arg(num(floorR), num(w), num(0.5 * w)));
        return;
    }
    if (finish != u"None" && size >= 0.5 * w) {
        c.fail(QStringLiteral("finish_size %1 is too big for a groove %2 wide (the two lips' %3 would meet across it): give finish_size less than %4")
                   .arg(num(size), num(w), finish.toLower(), num(0.5 * w)));
        return;
    }
    const double v0 = c.details({*id}).value(*id).value(QStringLiteral("volume")).toDouble();
    if (!c.select(QList<qint64>{*id} + curves)) return;
    if (!c.run(QStringLiteral("Groove Width=%1 Depth=%2 Edge=%3 EdgeSize=%4 FloorRadius=%5").arg(num(w), num(d), finish, num(size), num(floorR)))) return;
    relay(c, QStringLiteral("Groove"));
    solidLine(c, *id, QStringLiteral("solid"));
    const double v1 = c.details({*id}).value(*id).value(QStringLiteral("volume")).toDouble();
    if (v0 > 0 && v1 > 0) c.results << QStringLiteral("material cut away: %1").arg(shown(v0 - v1));
}

// ------------------------------------------------------------------------------------------------- recess
void opRecess(Run& c, const QJsonObject& a)
{
    const auto id = resolveOne(c, a.value(QStringLiteral("id")), QStringLiteral("id"));
    if (!id) return;
    if (!a.value(QStringLiteral("face")).isDouble()) {
        c.fail(QStringLiteral("give face= the flat face's index (list_faces)"));
        return;
    }
    const int face = a.value(QStringLiteral("face")).toInt();
    const double depth = numberArg(a, "depth", 0), margin = numberArg(a, "margin", 0), draft = numberArg(a, "draft", 0);
    if (depth == 0) {
        c.fail(QStringLiteral("give depth= (more than 0 pressed in; less than 0 a pad raised)"));
        return;
    }
    QList<qint64> curve;
    if (a.contains(QStringLiteral("curve"))) {
        curve = resolveList(c, a.value(QStringLiteral("curve")), QStringLiteral("curve"));
        if (curve.size() != 1) {
            if (c.ok()) c.fail(QStringLiteral("curve= is one closed curve (the recess's outline)"));
            return;
        }
    } else if (!(margin > 0)) {
        c.fail(QStringLiteral("give margin= (how far inside the face's border the recess starts) or curve= (a closed outline)"));
        return;
    }
    QString refused;
    const QString finish = finishWord(a.value(QStringLiteral("finish")), true, refused);
    if (finish.isEmpty()) {
        c.fail(refused);
        return;
    }
    const double size = numberArg(a, "finish_size", 0), floorR = numberArg(a, "floor_radius", 0);
    if (finish != u"None" && !(size > 0)) {
        c.fail(QStringLiteral("finish=%1 needs finish_size= (the rim's radius, chamfer or blend width)").arg(finish.toLower()));
        return;
    }
    if (!curve.isEmpty()) {
        if (!c.select(curve)) return;
    } else if (!c.run(QStringLiteral("SelNone"))) {
        return;
    }
    if (!c.run(QStringLiteral("Recess Depth=%1 Margin=%2 Draft=%3 Edge=%4 EdgeSize=%5 FloorRadius=%6")
                   .arg(num(depth), num(margin > 0 ? margin : 1), num(draft), finish, num(size), num(floorR)),
               true))
        return;
    if (!c.give({{"part", QJsonObject{{"id", *id}, {"face", face}}}}, false)) return;
    relay(c, QStringLiteral("Recess"));
    solidLine(c, *id, QStringLiteral("solid"));
}

// ------------------------------------------------------------------------------------------------- boolean
void opBoolean(Run& c, const QJsonObject& a)
{
    const QString kind = a.value(QStringLiteral("kind")).toString(QStringLiteral("union")).toLower();
    if (kind != u"union" && kind != u"difference") {
        c.fail(QStringLiteral("kind is union or difference (intersection makes no new seams to round)"));
        return;
    }
    const QList<qint64> ids = resolveIds(c, a);
    if (ids.isEmpty()) return;
    QList<qint64> cutters;
    if (kind == u"difference") {
        if (!a.contains(QStringLiteral("cutters"))) {
            c.fail(QStringLiteral("difference needs cutters= (the solids taken away)"));
            return;
        }
        cutters = resolveList(c, a.value(QStringLiteral("cutters")), QStringLiteral("cutters"));
        if (cutters.isEmpty()) return;
    } else if (ids.size() < 2) {
        c.fail(QStringLiteral("union needs two or more solids: ids=[a, b]"));
        return;
    }
    const double fillet = numberArg(a, "fillet", 0);
    if (fillet < 0) {
        c.fail(QStringLiteral("fillet= is the seams' radius (0: none)"));
        return;
    }
    QString refused;
    const QString finish = a.contains(QStringLiteral("finish")) ? finishWord(a.value(QStringLiteral("finish")), false, refused) : QStringLiteral("Fillet");
    if (finish.isEmpty()) {
        c.fail(refused);
        return;
    }
    const QString keep = a.value(QStringLiteral("keep")).toBool(false) ? QStringLiteral("No") : QStringLiteral("Yes");
    const QString opts = QStringLiteral("Fillet=%1 FilletType=%2 DeleteInput=%3").arg(num(fillet), finish, keep);
    if (!c.select(ids)) return;
    if (kind == u"union") {
        if (!c.run(QStringLiteral("BooleanUnion ") + opts)) return;
    } else {
        if (!c.run(QStringLiteral("BooleanDifference ") + opts, true)) return;
        if (!c.select(cutters) || !c.give({{"key", "Enter"}}, false)) return;
    }
    const QList<qint64> made = c.made;
    relay(c, kind == u"union" ? QStringLiteral("BooleanUnion") : QStringLiteral("BooleanDifference"));
    for (qint64 m : made) solidLine(c, m, QStringLiteral("result"));
}

// ------------------------------------------------------------------------------------------------- fillet_chain
void opFilletChain(Run& c, const QJsonObject& a)
{
    const auto id = resolveOne(c, a.value(QStringLiteral("id")), QStringLiteral("id"));
    if (!id) return;
    // Card 37B (a_hard_12): edge= and face= take one index or a list; several separate chains (a tower's four upright
    // corners) are done in one call, each edge with the edges tangent to it, each face's edges round it.
    auto indices = [](const QJsonValue& v, bool& bad) {
        QList<int> out;
        if (v.isUndefined()) return out;
        for (const auto& x : v.isArray() ? v.toArray() : QJsonArray{v}) {
            if (!x.isDouble() || x.toDouble() < 0) bad = true;
            else if (!out.contains(x.toInt())) out << x.toInt();
        }
        return out;
    };
    bool bad = false;
    QList<int> edges = indices(a.value(QStringLiteral("edge")), bad);
    const QList<int> faces = indices(a.value(QStringLiteral("face")), bad);
    if (a.contains(QStringLiteral("where"))) {
        // Card 39J3: the edges by where they are (list_edges' where=: {"z": "max"}, {"face": {...}}, {"near": [x, y, z]}).
        if (!edges.isEmpty() || !faces.isEmpty()) {
            c.fail(QStringLiteral("give where= or edge= / face=, not both"));
            return;
        }
        const QJsonObject listed = c.tool(QStringLiteral("list_edges"), {{"id", *id}, {"where", a.value(QStringLiteral("where"))}});
        const QString t = textOf(listed);
        if (listed.value(QStringLiteral("isError")).toBool()) {
            c.fail(t.section(QLatin1Char('\n'), 0, 0));
            return;
        }
        for (const QString& l : t.split(QLatin1Char('\n'))) {
            const QJsonObject row = QJsonDocument::fromJson(l.trimmed().toUtf8()).object();
            if (row.value(QStringLiteral("index")).isDouble()) edges << row.value(QStringLiteral("index")).toInt();
        }
        if (edges.isEmpty()) {
            c.fail(QStringLiteral("no edge of %1 meets where=%2 (list_edges with the same where= shows the edges)")
                       .arg(*id)
                       .arg(QString::fromUtf8(QJsonDocument(a.value(QStringLiteral("where")).toObject()).toJson(QJsonDocument::Compact))));
            return;
        }
        QStringList shown;
        for (int e : edges) shown << QString::number(e);
        c.results << QStringLiteral("edges by where=: %1").arg(shown.join(QStringLiteral(", ")));
    }
    if (bad || (edges.isEmpty() && faces.isEmpty())) {
        c.fail(QStringLiteral("give edge= (it and the edges tangent to it, end to end), face= (the edges round it): an index or a list, "
                              "e.g. edge=[0, 2, 4, 6] for four separate corners (list_edges / list_faces), or where= (the edges by where "
                              "they are: {\"z\": \"max\"})"));
        return;
    }
    const double r = numberArg(a, "radius", 0), r2 = numberArg(a, "end_radius", 0);
    if (!(r > 0)) {
        c.fail(QStringLiteral("give radius= (more than 0; with end_radius= it runs from radius at the chain's start to end_radius at its end)"));
        return;
    }
    QString refused;
    const QString finish = a.contains(QStringLiteral("finish")) ? finishWord(a.value(QStringLiteral("finish")), false, refused) : QStringLiteral("Fillet");
    if (finish.isEmpty()) {
        c.fail(refused);
        return;
    }
    const QString line = QStringLiteral("FilletChain Radius=%1 EndRadius=%2 Type=%3").arg(num(r), num(r2), finish);
    if (edges.size() + faces.size() == 1) {
        if (!c.run(line, true)) return;
        QJsonObject part{{"id", *id}};
        if (!edges.isEmpty()) part["edge"] = edges[0];
        else part["face"] = faces[0];
        if (!c.give({{"part", part}}, false)) return;
    } else {
        if (!edges.isEmpty() && !c.pickParts(*id, "edges", edges)) return;
        if (!faces.isEmpty() && !c.pickParts(*id, "faces", faces, !edges.isEmpty())) return;
        if (!c.run(line)) return;
    }
    relay(c, QStringLiteral("FilletChain"));
    solidLine(c, *id, QStringLiteral("solid"));
}

// ------------------------------------------------------------------------------------------------- mirror_feature
void opMirrorFeature(Run& c, const QJsonObject& a)
{
    const auto id = resolveOne(c, a.value(QStringLiteral("id")), QStringLiteral("id"));
    if (!id) return;
    QList<int> features, faces;
    const QJsonValue fv = a.value(QStringLiteral("feature"));
    for (const auto& v : fv.isArray() ? fv.toArray() : QJsonArray{fv}) {
        if (v.isDouble()) features << v.toInt();
        else if (v.isObject() && v.toObject().value(QStringLiteral("feature")).isDouble()) features << v.toObject().value(QStringLiteral("feature")).toInt();
    }
    for (const auto& v : a.value(QStringLiteral("faces")).toArray())
        if (v.isDouble()) faces << v.toInt();
    if (features.isEmpty() && faces.isEmpty()) {
        c.fail(QStringLiteral("give feature= (its number from list_features, or a list: a boss and the hole through it, [2, 3]) or faces=[...]"));
        return;
    }
    const QString plane = a.value(QStringLiteral("plane")).toString(QStringLiteral("x")).toUpper();
    if (plane != u"X" && plane != u"Y" && plane != u"Z") {
        c.fail(QStringLiteral("plane is \"x\" (the YZ plane through the solid's middle, across x), \"y\" or \"z\""));
        return;
    }
    const double margin = numberArg(a, "margin", 0);
    if (!c.run(QStringLiteral("MirrorFeature Plane=%1 Margin=%2").arg(plane, num(margin)), true)) return;
    for (int f : features)
        if (!c.give({{"feature", QJsonObject{{"id", *id}, {"feature", f}}}})) return;
    for (int f : faces)
        if (!c.give({{"part", QJsonObject{{"id", *id}, {"face", f}}}})) return;
    if (!c.give({{"key", "Enter"}}, false)) return;
    relay(c, QStringLiteral("MirrorFeature"));
    solidLine(c, *id, QStringLiteral("solid"));
    // How symmetric the solid is now across that plane (check symmetry: read only, not a step of the intent).
    const QString t = textOf(c.tool(QStringLiteral("check"), {{"ids", QJsonArray{*id}}, {"checks", QJsonArray{"symmetry"}}, {"symmetry", plane.toLower()}}));
    for (const QString& l : t.split(QLatin1Char('\n'))) {
        const QJsonObject row = QJsonDocument::fromJson(l.trimmed().toUtf8()).object();
        if (row.value(QStringLiteral("check")).toString() == u"symmetry")
            c.results << QStringLiteral("check symmetry: %1 %2").arg(row.value(QStringLiteral("pass")).toBool() ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                                                                   row.value(QStringLiteral("summary")).toString());
    }
}

// ------------------------------------------------------------------------------------------------- round_corners
void opRoundCorners(Run& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (ids.isEmpty()) return;
    const double r = numberArg(a, "radius", 0);
    if (!(r > 0)) {
        c.fail(QStringLiteral("give radius= (more than 0)"));
        return;
    }
    const QString cont = a.value(QStringLiteral("continuity")).toString(QStringLiteral("G2")).toUpper();
    if (cont != u"G1" && cont != u"G2") {
        c.fail(QStringLiteral("continuity is G1 (arcs) or G2 (curvature-continuous blends; the default)"));
        return;
    }
    if (!c.select(ids)) return;
    if (!c.run(QStringLiteral("FilletCorners Continuity=%1 %2").arg(cont == u"G2" ? QStringLiteral("Curvature") : QStringLiteral("Arc"), num(r)))) return;
    relay(c, QStringLiteral("FilletCorners"));
}

// ------------------------------------------------------------------------------------------------- the table
struct Op {
    const char* name;
    std::function<void(Run&, const QJsonObject&)> run;
    QStringList args;
    const char* what;
    const char* example;
    const char* exampleNote;
};

const std::vector<Op>& ops()
{
    static const std::vector<Op> t = {
        {"groove", opGroove, {"id", "curve", "width", "depth", "finish", "finish_size", "floor_radius"},
         "A parting line: a groove width= wide and depth= deep cut along a curve lying on the solid (curve=, or a list), across "
         "as many faces as it runs over (its walls follow the surface's normals; round a sharp edge they turn over about a "
         "width); a closed curve makes a ring. finish= none (default), fillet, chamfer or blend (curvature-continuous, G2) "
         "with finish_size= on its lips; floor_radius= rounds the floor's edges. Answers the width and depth measured back "
         "along it, the faces crossed, and for the lips the new faces' smallest radius and their seams (G0 / G1 / G2). Groove.",
         R"({"op": "groove", "id": 1, "curve": 2, "width": 2, "depth": 1, "finish": "fillet", "finish_size": 0.3})",
         "A 2 wide, 1 deep groove along curve 2 on solid 1, its lips rounded 0.3."},
        {"recess", opRecess, {"id", "face", "curve", "depth", "margin", "draft", "finish", "finish_size", "floor_radius"},
         "A flat face pressed in by depth= (less than 0: a pad raised) inside its border inset by margin=, or inside a closed "
         "curve= (put flat on the face); draft= degrees the walls lean (a bevelled inset); finish= none, fillet, chamfer or "
         "blend with finish_size= on the rim, floor_radius= on the floor. Answers the depth measured, the floor's area, the "
         "rim's rounding (radius, G1 / G2). Recess.",
         R"({"op": "recess", "id": 1, "face": 1, "depth": 2, "margin": 3, "draft": 5, "finish": "chamfer", "finish_size": 0.5})",
         "Face 1 of solid 1 pressed in 2, 3 inside its border, walls leaning 5 degrees, the rim chamfered 0.5."},
        {"boolean", opBoolean, {"kind", "id", "ids", "cutters", "fillet", "finish", "keep"},
         "BooleanUnion (kind=union, ids= the solids) or BooleanDifference (kind=difference, ids= kept, cutters= taken away) "
         "with fillet= the radius the seams get where the solids met (finish= fillet (default), chamfer or blend for G2), all "
         "in one step; keep=true keeps the inputs. If the seams cannot be rounded nothing is changed and the answer says "
         "why. Answers the seams rounded, the new faces' smallest radius and their seams' G0 / G1 / G2.",
         R"({"op": "boolean", "kind": "union", "ids": [1, 4], "fillet": 1})", "Solids 1 and 4 united, the edges where they met rounded 1."},
        {"fillet_chain", opFilletChain, {"id", "edge", "face", "where", "radius", "end_radius", "finish"},
         "A chain of edges rounded in one go: edge= (it and the edges tangent to it, end to end) or face= (the edges round "
         "it, corners and all), each an index or a list, or where= (the edges by where they are: {\"z\": \"max\"}) (several separate chains in one call: edge=[0, 2, 4, 6], a tower's "
         "four upright corners), radius=, end_radius= for a radius that runs from radius at the chain's start to end_radius "
         "at its end (by length; fillet only), finish= fillet (default), chamfer or blend (G2). Answers the chain's edges "
         "and length, the kernel, the new faces' smallest radius and their seams. FilletChain.",
         R"({"op": "fillet_chain", "id": 1, "face": 1, "radius": 1})", "The four edges round face 1 of solid 1 rounded 1."},
        {"mirror_feature", opMirrorFeature, {"id", "feature", "faces", "plane", "margin"},
         "A feature of a solid put again at its mirror image across plane= \"x\" (the YZ plane through the solid's middle), "
         "\"y\" or \"z\": a rib, or a boss with the hole through it (feature=[boss, hole], numbers from list_features; or "
         "faces=[...]). The box round it (grown by margin=, default 2 % of its size) is cut out, mirrored into place, and "
         "what was there taken away, so the hole comes over too; the base round it should be symmetric. Answers the box, "
         "the volume before and after and check symmetry. MirrorFeature.",
         R"({"op": "mirror_feature", "id": 1, "feature": [0, 1], "plane": "x"})", "Features 0 and 1 of solid 1 (a boss and its hole) mirrored across its middle in x."},
        {"round_corners", opRoundCorners, {"id", "ids", "radius", "continuity"},
         "Every sharp corner of curves rounded: continuity=G2 (default) curvature-continuous blends from the tangent points of "
         "an arc of radius= (no seam in a reflection; the answer gives the tightest bend), G1 arcs. FilletCorners.",
         R"({"op": "round_corners", "id": 3, "radius": 4, "continuity": "G2"})", "Curve 3's corners rounded G2 from the tangent points of radius 4."},
    };
    return t;
}

const Op* opNamed(const QString& n)
{
    for (const Op& o : ops())
        if (n == QLatin1String(o.name)) return &o;
    return nullptr;
}

}  // namespace

QStringList opNames()
{
    QStringList n;
    for (const Op& o : ops()) n << QLatin1String(o.name);
    return n;
}

QJsonObject intentProperties()
{
    QJsonObject ref{{"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "string"}}}}};
    QJsonObject refs{{"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "string"}},
                                          QJsonObject{{"type", "array"}, {"items", ref}}}}};
    QJsonObject curve = refs, cutters = refs, feature{{"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}}}}};
    curve["description"] = QStringLiteral("groove: the curve (or curves) on the solid it runs along; recess: a closed outline.");
    cutters["description"] = QStringLiteral("boolean kind=difference: the solids taken away.");
    feature["description"] = QStringLiteral("mirror_feature: the feature's number (list_features) or several, [boss, hole].");
    // Card 37B: an index or a list of them.
    auto intOrList = [](const QString& d) {
        return QJsonObject{{"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}}}},
                           {"description", d}};
    };
    return QJsonObject{
        {"curve", curve},
        {"width", prop("number", QStringLiteral("groove: the groove's width."))},
        {"depth", prop("number", QStringLiteral("groove: its depth. recess: how far pressed in (less than 0: a pad raised)."))},
        {"finish", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"none", "fillet", "chamfer", "blend"}},
                               {"description", QStringLiteral("groove, recess: the lips' / rim's finish; boolean: the seams'; fillet_chain: the edges'. blend is curvature-continuous (G2).")}}},
        {"finish_size", prop("number", QStringLiteral("groove, recess: the finish's radius, chamfer or blend width."))},
        {"floor_radius", prop("number", QStringLiteral("groove, recess: the floor's edges rounded with this."))},
        {"face", intOrList(QStringLiteral("recess: the flat face (list_faces). fillet_chain: the face whose edges round it are rounded (or a list of faces)."))},
        {"margin", prop("number", QStringLiteral("recess: how far inside the face's border. mirror_feature: the box's margin round the feature."))},
        {"draft", prop("number", QStringLiteral("recess: degrees the walls lean (0 square to the face)."))},
        {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"union", "difference"}}, {"description", QStringLiteral("boolean: union or difference.")}}},
        {"cutters", cutters},
        {"fillet", prop("number", QStringLiteral("boolean: the radius the seams get (0: none)."))},
        {"keep", prop("boolean", QStringLiteral("boolean: keep the inputs."))},
        {"edge", intOrList(QStringLiteral("fillet_chain: an edge (list_edges): it and the edges tangent to it; a list for several separate chains at once."))},
        {"radius", prop("number", QStringLiteral("fillet_chain: the radius (at the chain's start). round_corners: the arcs' radius."))},
        {"end_radius", prop("number", QStringLiteral("fillet_chain: the radius at the chain's end (variable)."))},
        {"feature", feature},
        {"faces", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("mirror_feature: the feature's faces instead of feature=.")}}},
        {"plane", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"x", "y", "z"}}, {"description", QStringLiteral("mirror_feature: across x (the YZ plane through the solid's middle), y or z.")}}},
        {"continuity", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"G1", "G2"}}, {"description", QStringLiteral("round_corners: G2 (default) or G1 arcs.")}}},
    };
}

QJsonArray opsDescribed()
{
    QJsonArray out;
    for (const Op& o : ops())
        out.append(QJsonObject{{"op", QLatin1String(o.name)},
                               {"arguments", QJsonArray::fromStringList(o.args)},
                               {"what", QString::fromUtf8(o.what)},
                               {"example", QJsonObject{{"arguments", QJsonDocument::fromJson(o.example).object()}, {"what_it_does", QString::fromUtf8(o.exampleNote)}}}});
    return out;
}

QString argumentsError(const QJsonObject& a)
{
    const QString name = a.value(QStringLiteral("op")).toString();
    const Op* o = opNamed(name);
    if (!o) return QStringLiteral("error: intent has no op '%1'. Nothing was done.").arg(name);
    QStringList unknown;
    for (auto it = a.begin(); it != a.end(); ++it)
        if (it.key() != u"op" && it.key() != u"dry_run" && !o->args.contains(it.key())) unknown << it.key();
    if (!unknown.isEmpty())
        return QStringLiteral("error: intent op=%1 does not know %2 %3 (its arguments: %4, dry_run; describe_tool name=intent op=%1 shows them with an example). Nothing was done.")
            .arg(name, unknown.size() == 1 ? QStringLiteral("the argument") : QStringLiteral("the arguments"), unknown.join(QStringLiteral(", ")),
                 o->args.join(QStringLiteral(", ")));
    return {};
}

QJsonObject call(const IntentHost& host, const QJsonObject& a)
{
    if (const QString why = argumentsError(a); !why.isEmpty()) return textResult(why, true);
    const QString name = a.value(QStringLiteral("op")).toString();
    const Op* o = opNamed(name);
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
    const QJsonObject begun = host.ask({{"cmd", "plan"}, {"action", "begin"}, {"mode", dry ? "dry_run" : "run"}, {"steps", 0},
                                        {"summary", QString()}, {"label", label}});
    if (!begun.value(QStringLiteral("ok")).toBool()) return textResult(begun.value(QStringLiteral("error")).toString(QStringLiteral("refused")), true);
    const QHash<qint64, QJsonObject> before = sceneNow();
    Run c(host);
    o->run(c, a);
    if (c.ok() && c.waiting) c.fail(QStringLiteral("%1 was left waiting").arg(c.waitingFor));
    // A command left waiting after a failure is stopped before the plan ends (it would hold the command line).
    if (!c.ok() && c.waiting) host.call(QStringLiteral("send_input"), {{"key", "Escape"}});
    const QHash<qint64, QJsonObject> after = sceneNow();
    QStringList objects;
    for (auto it = after.begin(); it != after.end(); ++it) {
        const auto was = before.constFind(it.key());
        QStringList size;
        for (const auto& v : it->value(QStringLiteral("size")).toArray()) size << shown(v.toDouble());
        const QString line = QStringLiteral("id %1 %2 %3").arg(it.key()).arg(it->value(QStringLiteral("kind")).toString(), size.join(QStringLiteral(" x ")));
        if (was == before.cend()) objects << QStringLiteral("new: ") + line;
        else if (was->value(QStringLiteral("stamp")) != it->value(QStringLiteral("stamp"))) objects << QStringLiteral("changed: ") + line;
    }
    for (auto it = before.begin(); it != before.end(); ++it)
        if (!after.contains(it.key())) objects << QStringLiteral("removed: id %1 %2").arg(it.key()).arg(it->value(QStringLiteral("kind")).toString());
    std::sort(objects.begin(), objects.end(), [](const QString& x, const QString& y) {
        auto key = [](const QString& s) { return s.section(QLatin1Char(' '), 2, 2).toLongLong(); };
        return key(x) < key(y);
    });
    // Many new objects (panels, slabs): the first and last few.
    if (objects.size() > 24) {
        const int n = int(objects.size());
        objects = objects.mid(0, 10) + QStringList{QStringLiteral("... %1 more ...").arg(n - 20)} + objects.mid(n - 10);
    }
    QStringList names;
    for (const QString& cmd : c.commands)
        if (cmd.startsWith(QStringLiteral("run_command \""))) {
            const QString n = cmd.mid(13).section(QLatin1Char(' '), 0, 0).remove(QLatin1Char('"'));
            if (!names.contains(n)) names << n;
        }
    const bool keep = c.ok() && !dry;
    const QJsonObject ended = host.ask({{"cmd", "plan"}, {"action", "end"}, {"keep", keep}, {"steps", int(c.commands.size())},
                                        {"summary", names.join(QStringLiteral(", "))},
                                        {"note", c.ok() ? QString() : QStringLiteral("%1 failed: %2").arg(label, c.error)}});
    QStringList out;
    if (!c.ok()) {
        out << QStringLiteral("error: intent %1 failed at step %2: %3").arg(name).arg(c.commands.size()).arg(c.error)
            << (dry ? QStringLiteral("(dry run) The model is as it was.") : QStringLiteral("Every step was taken back: the model is as it was before the intent (nothing to undo)."));
    } else if (dry) {
        out << QStringLiteral("dry run: intent %1 would run %2 steps; done on a copy, the model, the window and the undo history are as they were.")
                   .arg(name).arg(c.commands.size());
    } else {
        out << QStringLiteral("intent %1 done: %2 steps as one undo step (%3); undo once takes it all back.")
                   .arg(name).arg(c.commands.size()).arg(ended.value(QStringLiteral("undo")).toString(QStringLiteral("[AI] ") + label));
    }
    if (!c.results.isEmpty()) {
        out << QStringLiteral("result:");
        for (const QString& r : c.results) out << QStringLiteral("  ") + r;
    }
    for (const QString& n : c.notes) out << QStringLiteral("note: ") + n;
    if (c.ok()) {
        out << (dry ? QStringLiteral("objects it would make or change (ids as a run makes them):") : QStringLiteral("objects:"));
        if (objects.isEmpty()) out << QStringLiteral("  none new, changed or removed");
        for (const QString& l : objects) out << QStringLiteral("  ") + l;
    }
    out << QStringLiteral("commands (what the intent ran, in order; the same calls do it by hand):");
    for (const QString& cmd : c.commands) out << QStringLiteral("  ") + cmd;
    return textResult(out.join(QLatin1Char('\n')), !c.ok());
}

const char* const kInstructions =
    "\n\nHard surface: intent op=groove id=SOLID curve=CRV width= depth= finish=fillet|chamfer|blend finish_size= cuts a "
    "parting line along a curve on the solid over any number of faces and answers the width and depth measured back; "
    "op=recess id= face= depth= margin= draft= presses a flat face in (depth < 0 raises a pad); op=boolean kind=union|difference "
    "fillet=R rounds the seams in the same step; op=fillet_chain face= (the edges round it) or edge= (its tangent chain) "
    "radius= end_radius=; op=mirror_feature feature=[boss, hole] plane=x copies a rib or a boss with its hole across the "
    "part; op=round_corners continuity=G2 rounds a curve's corners curvature-continuously. Each answers the new faces' "
    "smallest radius and whether they meet their neighbours G1 or G2 (blend = G2). BlendEdge now does a ring of edges round "
    "a face; OffsetSrf Solid=Yes fits a free-form surface within 0.1 % of the distance when the model tolerance is too tight.";

}  // namespace dnmcp::hard
