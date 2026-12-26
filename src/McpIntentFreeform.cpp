// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 34B (docs/commands/ai_freeform.md): MCP's `intent` tool, the free-form building ops (see McpIntentFreeform.h).
// The answers are English, for the AI client (as the bridge's other answers).
#include "McpIntentFreeform.h"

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

#include "core/IntentFreeform.h"
#include "core/Loft.h"

namespace dnmcp::freeform {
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

std::optional<std::array<double, 3>> pointOf(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() != 3 || !a[0].isDouble() || !a[1].isDouble() || !a[2].isDouble()) return std::nullopt;
    return std::array<double, 3>{a[0].toDouble(), a[1].toDouble(), a[2].toDouble()};
}
QString pt(const std::array<double, 3>& p) { return num(p[0]) + QLatin1Char(',') + num(p[1]) + QLatin1Char(',') + num(p[2]); }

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

// An edge given as {"id": 4, "edge": 2}: the part send_input takes.
std::optional<QJsonObject> edgeRef(Run& c, const QJsonValue& v, const QString& arg)
{
    const QJsonObject o = v.toObject();
    if (!o.value(QStringLiteral("edge")).isDouble()) {
        c.fail(QStringLiteral("%1 is {\"id\": ID, \"edge\": N} (list_edges gives the edge numbers; a surface's open edges are the ones with one face)").arg(arg));
        return std::nullopt;
    }
    auto id = resolveOne(c, o.value(QStringLiteral("id")), arg);
    if (!id) return std::nullopt;
    return QJsonObject{{"id", *id}, {"edge", o.value(QStringLiteral("edge")).toInt()}};
}

// Batch 35 (34A's numbers in the answers): `check` (continuity, fairness ...) on these objects, and between them and
// `against`: each result's summary as one line "check continuity: ...". Read only (not one of the commands to type).
QStringList checked(Run& c, const QList<qint64>& ids, const QList<qint64>& against, const QString& check)
{
    QJsonArray a, b;
    for (qint64 i : ids) a.append(i);
    for (qint64 i : against) b.append(i);
    QJsonObject req{{"cmd", "check"}, {"ids", a}, {"checks", QJsonArray{check}}};
    if (!b.isEmpty()) req[QStringLiteral("against")] = b;
    const QJsonObject r = c.ask(req);
    QStringList out;
    for (const auto& v : r.value(QStringLiteral("results")).toArray()) {
        const QString s = v.toObject().value(QStringLiteral("summary")).toString();
        if (!s.isEmpty()) out << QStringLiteral("check %1: %2").arg(check, s);
    }
    if (out.isEmpty() && r.contains(QStringLiteral("error"))) out << QStringLiteral("check %1: %2").arg(check, r.value(QStringLiteral("error")).toString());
    return out;
}

// G0 / G1 / G2 (or position / tangency / curvature) as the commands' option words; empty for one not known.
QString continuityWord(const QJsonValue& v, QString& refused)
{
    const QString s = v.toString().trimmed().toLower();
    if (s == u"g0" || s == u"position") return QStringLiteral("Position");
    if (s == u"g1" || s == u"tangency" || s == u"tangent") return QStringLiteral("Tangency");
    if (s == u"g2" || s == u"curvature") return QStringLiteral("Curvature");
    if (s == u"g3")
        refused = QStringLiteral("G3 is not offered yet: BlendSrf and MatchSrf go up to G2 (curvature); ask for G2");
    else
        refused = QStringLiteral("continuity is G0, G1 or G2 (position, tangency, curvature), not \"%1\"").arg(v.toString());
    return {};
}

// The scene's and get_object's kinds of curve: NurbsCurve, PolyCurve, LineCurve, ArcCurve, PolylineCurve ...
bool isCurve(const QString& kind) { return kind.endsWith(QStringLiteral("Curve")) || kind == u"curve"; }

double timeSince(const QElapsedTimer& t) { return double(t.elapsed()) / 1000.0; }

// ------------------------------------------------------------------------------------------------- envelope
// Sections rebuilt (when they are chains of pieces, or when points= is given) as cubic curves with as many control
// points each, until the deviation is within `maxDev`: the loft of compatible single-span curves stays light and smooth.
// Returns the copies (the originals stay); empty with c.error on failure.
QList<qint64> rebuiltSections(Run& c, const QList<qint64>& ids, int points, double maxDev, QStringList& said, double* deviation = nullptr)
{
    std::vector<int> within, over;
    const int most = 256;
    int n = points > 0 ? points : 0;
    if (!c.select(ids)) return {};
    bool started = false;
    while (c.ok()) {
        if (n == 0) n = dn::intent::nextPointCount(16, most, within, over);
        if (!started) {
            if (!c.run(QStringLiteral("Rebuild Degree=3 DeleteInput=No PointCount=%1").arg(n), true)) return {};
            started = true;
        } else if (!c.give({{"text", QStringLiteral("PointCount=%1").arg(n)}})) {
            return {};
        }
        const auto dev = c.saidNumber(QStringLiteral("Maximum deviation"));
        if (!dev) {
            c.fail(QStringLiteral("Rebuild did not say its deviation (%1)").arg(c.said.join(QStringLiteral(" / "))));
            return {};
        }
        (*dev <= maxDev ? within : over).push_back(n);
        if (points > 0) break;
        const int next = dn::intent::nextPointCount(16, most, within, over);
        if (next == 0) {
            // The smallest within (or the most tried when none is): set it again if the last one tried was another.
            int best = within.empty() ? most : *std::min_element(within.begin(), within.end());
            if (best != n && !c.give({{"text", QStringLiteral("PointCount=%1").arg(best)}})) return {};
            n = best;
            break;
        }
        n = next;
    }
    const auto dev = c.saidNumber(QStringLiteral("Maximum deviation"));
    if (deviation && dev) *deviation = *dev;
    if (!c.finish()) return {};
    said << QStringLiteral("sections rebuilt as cubic curves with %1 control points each (deviation %2 from the originals, the copies used and then deleted)")
                .arg(n).arg(dev ? shown(*dev) : QStringLiteral("?"));
    if (dev && *dev > maxDev) said << QStringLiteral("(%1 points still deviate %2, more than max_deviation %3)").arg(n).arg(shown(*dev), shown(maxDev));
    return c.made;
}

void opEnvelope(Run& c, const QJsonObject& a)
{
    QElapsedTimer timer;
    timer.start();
    const QList<qint64> sections = resolveList(c, a.value(QStringLiteral("sections")), QStringLiteral("sections"));
    if (!c.ok()) return;
    std::optional<qint64> path;
    if (a.contains(QStringLiteral("path"))) path = resolveOne(c, a.value(QStringLiteral("path")), QStringLiteral("path"));
    if (!c.ok()) return;
    const bool closed = a.value(QStringLiteral("closed")).toBool(false);
    const bool cap = a.value(QStringLiteral("cap")).toBool(!closed);
    const QString cont = a.value(QStringLiteral("continuity")).toString(QStringLiteral("G2")).toUpper();
    if (cont != u"G1" && cont != u"G2") {
        c.fail(QStringLiteral("continuity is G1 or G2 (along the shell, through its sections)"));
        return;
    }
    const QString style = a.value(QStringLiteral("style")).toString(QStringLiteral("normal")).toLower();
    static const QHash<QString, QString> styles = {{"normal", "Normal"}, {"loose", "Loose"}, {"tight", "Tight"}, {"straight", "Straight"}, {"uniform", "Uniform"}};
    if (!styles.contains(style)) {
        c.fail(QStringLiteral("style is normal, loose, tight, straight or uniform"));
        return;
    }
    if (sections.size() < (path ? 1 : 2) && !a.contains(QStringLiteral("top_point")) && !a.contains(QStringLiteral("bottom_point"))) {
        c.fail(path ? QStringLiteral("give at least one section curve (sections=[...]) to sweep along the path")
                    : QStringLiteral("give two or more section curves (sections=[...]), bottom to top, or a path= to sweep one along"));
        return;
    }
    if (path && (closed || a.contains(QStringLiteral("top_point")) || a.contains(QStringLiteral("bottom_point")))) {
        c.fail(QStringLiteral("with path= the sections are swept along it: closed, top_point and bottom_point are for lofts"));
        return;
    }
    // What the sections are.
    const QHash<qint64, QJsonObject> det = c.details(sections + (path ? QList<qint64>{*path} : QList<qint64>{}));
    int chains = 0, corners = 0, mostPoints = 0, closedCount = 0;
    double longest = 0;
    for (qint64 id : sections) {
        const QJsonObject d = det.value(id);
        if (!isCurve(d.value(QStringLiteral("kind")).toString())) {
            c.fail(QStringLiteral("section %1 is not a curve (%2)").arg(id).arg(d.value(QStringLiteral("kind")).toString(QStringLiteral("not in the model"))));
            return;
        }
        const QString shape = d.value(QStringLiteral("shape")).toString();
        if (shape == u"polyline" || shape == u"line" || d.value(QStringLiteral("degree")).toInt() == 1) ++corners;
        else if (d.value(QStringLiteral("segments")).toInt() > 1) ++chains;
        mostPoints = std::max(mostPoints, d.value(QStringLiteral("control_points")).toInt());
        longest = std::max(longest, d.value(QStringLiteral("length")).toDouble());
        if (d.value(QStringLiteral("closed")).toBool()) ++closedCount;
    }
    if (closedCount != 0 && closedCount != sections.size()) {
        c.fail(QStringLiteral("the sections must be all closed or all open (%1 of %2 are closed)").arg(closedCount).arg(sections.size()));
        return;
    }
    if (path && !isCurve(det.value(*path).value(QStringLiteral("kind")).toString())) {
        c.fail(QStringLiteral("path %1 is not a curve").arg(*path));
        return;
    }
    // Chains of pieces (lines and blends joined) are what made Loft heavy: rebuilt to one cubic curve each.
    const int points = a.value(QStringLiteral("points")).toInt(0);
    // Card 37E: the default is one ten-thousandth of the longest section (9 on a 90 m plan; it was five times that, 45 on
    // a 30 m tower with no word of it), and the answer says how far the sections moved when they were rebuilt.
    // Card 59E-1: lowered again, to Loft's own limit for bringing sections to one structure (dn::kOneStructureShare, a
    // hundred-thousandth: 0.9 on a 90 m plan).
    const bool tolGiven = a.contains(QStringLiteral("max_deviation"));
    const double tolAbs = a.value(QStringLiteral("max_deviation")).toDouble(std::max(0.01, dn::kOneStructureShare * longest));
    QList<qint64> used = sections, temporary;
    QStringList said;
    if ((points > 0 || (cont == u"G2" && chains > 0)) && corners == 0) {
        double moved = -1;
        used = rebuiltSections(c, sections, points, tolAbs, said, &moved);
        if (!c.ok()) return;
        temporary += used;
        if (moved > tolAbs)
            c.notes << QStringLiteral("the rebuilt sections move up to %1 from yours, more than %2 (%3): the shell is that far off them; give more points= or "
                                      "a larger max_deviation= knowingly, or check deviation between the shell and the sections")
                           .arg(shown(moved), shown(tolAbs), tolGiven ? QStringLiteral("max_deviation") : QStringLiteral("the default, 0.001 % of the longest section"));
        else if (!tolGiven && moved >= 0)
            c.notes << QStringLiteral("the sections were rebuilt within %1 (moved up to %2; the default max_deviation, 0.001 % of the longest section: give "
                                      "max_deviation= for another)").arg(shown(tolAbs), shown(moved));
    } else if (corners > 0 && cont == u"G2") {
        c.notes << QStringLiteral("%1 section(s) have corners (polylines): the shell has creases along them, G0 there; round the corners first (FilletCorners, or BlendCrv for G2) for a smooth shell").arg(corners);
    }
    // End points (a dome or a point at the base).
    auto pointObject = [&](const char* key) -> std::optional<qint64> {
        const auto p = pointOf(a.value(QLatin1String(key)));
        if (!p) {
            c.fail(QStringLiteral("%1 is [x, y, z]").arg(QLatin1String(key)));
            return std::nullopt;
        }
        if (!c.run(QStringLiteral("Point %1").arg(pt(*p))) || c.made.size() != 1) {
            c.fail(QStringLiteral("the point for %1 could not be made").arg(QLatin1String(key)));
            return std::nullopt;
        }
        temporary << c.made.front();
        return c.made.front();
    };
    QList<qint64> loftList = used;
    if (a.contains(QStringLiteral("bottom_point")))
        if (auto p = pointObject("bottom_point")) loftList.prepend(*p);
    if (a.contains(QStringLiteral("top_point")))
        if (auto p = pointObject("top_point")) loftList.append(*p);
    if (!c.ok()) return;
    QElapsedTimer t;
    t.start();
    qint64 shell = -1;
    // With a path: one or two sections are swept along it (Sweep1). Three or more already set out the shape along the
    // path: they are lofted, in order, into ONE smooth surface (Sweep1 would make a face between every two sections,
    // and run past the end sections where the path meets them at a slant).
    const bool sweep = path && sections.size() < 3;
    if (path && !sweep)
        c.notes << QStringLiteral("%1 sections along path %2: lofted through them in order (one smooth face); give one or two sections to sweep them along the path (Sweep1)").arg(sections.size()).arg(*path);
    if (sweep) {
        if (!c.select({*path}) || !c.run(QStringLiteral("Sweep1"), true) || !c.select(used)) return;
        if (!c.give({{"key", "Enter"}})) return;
        if (!c.finish()) return;
    } else {
        if (!c.select(loftList)) return;
        // Card 59E-1: sections this op rebuilt already share one structure (cubic, as many points each, C2): Loft lofts them
        // as they are (Simplify=None), not rebuilt a second time (the two deviations would add up).
        if (!c.run(QStringLiteral("Loft Style=%1 Closed=%2%3").arg(styles.value(style), closed ? QStringLiteral("Yes") : QStringLiteral("No"),
                                                                temporary.isEmpty() ? QString() : QStringLiteral(" Simplify=None")),
                   true))
            return;
        if (!c.finish()) return;
        // Card 59E-1 (a_fluid_10): what style=loose gives, with Loft's own measure of it.
        if (style == u"loose") {
            const QString l = c.saidLine(QStringLiteral("Loose:"));
            const int at = l.indexOf(QStringLiteral("Loose:"));
            if (at >= 0) said << QStringLiteral("style loose") + l.mid(at + 5).section(QStringLiteral(" History"), 0, 0);
        }
        const QString structured = c.saidLine(QStringLiteral("brought to one structure"));
        if (!structured.isEmpty()) {
            const int at = structured.indexOf(QStringLiteral("The sections were brought"));
            if (at >= 0) said << QStringLiteral("Loft: ") + structured.mid(at).section(QStringLiteral(" History"), 0, 0).section(QStringLiteral(" Loose:"), 0, 0);
        }
    }
    if (c.made.isEmpty()) {
        c.fail(QStringLiteral("%1 made nothing").arg(sweep ? QStringLiteral("Sweep1") : QStringLiteral("Loft")));
        return;
    }
    shell = c.made.front();
    const double shapeTime = timeSince(t);
    QString capped;
    if (cap) {
        if (!c.select({shell}) || !c.run(QStringLiteral("Cap"))) return;
        capped = c.saidLine(QStringLiteral("capped"));
        if (capped.isEmpty()) capped = c.saidLine(QStringLiteral("opening"));
    }
    if (!temporary.isEmpty() && (!c.select(temporary) || !c.run(QStringLiteral("Delete")))) return;
    if (!c.select({shell})) return;
    const QJsonObject d = c.details({shell}).value(shell);
    const bool solid = d.value(QStringLiteral("closed")).toBool();
    const int faces = d.value(QStringLiteral("faces")).toInt();
    // Card 37E: the caps Cap said it made ("2 openings capped"), not every face but one: a side split in two was
    // reported as one cubic surface.
    int caps = cap ? std::min(2, std::max(0, faces - 1)) : 0;
    if (cap) {
        const QRegularExpressionMatch said = QRegularExpression(QStringLiteral("(\\d+) openings? capped")).match(capped);
        if (said.hasMatch()) caps = std::min(said.captured(1).toInt(), std::max(0, faces - 1));
    }
    c.results << QStringLiteral("shell: id %1, %2, %3 face(s)%4").arg(shell).arg(solid ? QStringLiteral("a closed solid") : QStringLiteral("open"))
                     .arg(faces).arg(solid ? QStringLiteral(", volume %1").arg(shown(d.value(QStringLiteral("volume")).toDouble())) : QString())
              << QStringLiteral("area %1; %2 sections%3").arg(shown(d.value(QStringLiteral("area")).toDouble())).arg(sections.size())
                     .arg(sweep ? QStringLiteral(" swept along curve %1").arg(*path) : closed ? QStringLiteral(" lofted round into a closed loop") : QStringLiteral(" lofted"));
    for (const QString& s : said) c.results << s;
    if (faces - caps <= 1)
        c.results << QStringLiteral("continuity: the side is one cubic surface: %1 inside, across every section (as smooth as the sections themselves)")
                         .arg(cont == u"G2" && corners == 0 ? QStringLiteral("G2") : QStringLiteral("G1 or better"));
    else
        c.results << QStringLiteral("continuity: the side is %1 faces (split along the sections' corners: creases there)").arg(faces - caps);
    if (cap) c.results << QStringLiteral("ends: %1 (flat caps meet the side at an edge: G0)").arg(capped.isEmpty() ? QStringLiteral("capped") : capped);
    c.results << checked(c, {shell}, {}, QStringLiteral("continuity"));  // measured: the side's own seams and the caps' edges
    c.results << QStringLiteral("time: %1 s (the %2 %3 s)").arg(shown(timeSince(timer))).arg(sweep ? QStringLiteral("sweep") : QStringLiteral("loft")).arg(shown(shapeTime));
    if (!solid && cap) c.notes << QStringLiteral("the shell is not closed: an end opening is not flat (Cap fills flat ones only); give top_point= for a dome-like end, or flat end sections");
}

// ------------------------------------------------------------------------------------------------- floors
void opFloors(Run& c, const QJsonObject& a)
{
    QElapsedTimer timer;
    timer.start();
    const auto id = resolveOne(c, a.value(QStringLiteral("id")), QStringLiteral("id"));
    if (!id) return;
    const double h = a.value(QStringLiteral("height")).toDouble(0);
    if (!(h > 0)) {
        c.fail(QStringLiteral("give height= the storey height (floor to floor)"));
        return;
    }
    const double t = a.value(QStringLiteral("thickness")).toDouble(0.075 * h);
    if (!(t > 0) || t >= h) {  // card 35L-B: with a value that works
        c.fail(QStringLiteral("thickness is more than 0 and less than the storey height (slabs %1 thick every %2 would fill the storeys): give "
                              "thickness less than %2, e.g. %3").arg(shown(t), shown(h), shown(0.075 * h)));
        return;
    }
    const QJsonObject row = c.scene().value(*id);
    const QJsonArray mn = row.value(QStringLiteral("min")).toArray(), mx = row.value(QStringLiteral("max")).toArray();
    if (mn.size() != 3) {
        c.fail(QStringLiteral("object %1 is not in the model").arg(*id));
        return;
    }
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double bottom = mn[2].toDouble(), top = mx[2].toDouble();
    const std::vector<double> levels = dn::intent::floorLevels(bottom, top, h, a.value(QStringLiteral("first")).toDouble(nan),
                                                               a.value(QStringLiteral("last")).toDouble(nan), a.value(QStringLiteral("count")).toInt(0), t);
    if (levels.empty()) {
        c.fail(QStringLiteral("no floor levels between z %1 and %2 at height %3").arg(shown(bottom), shown(top), shown(h)));
        return;
    }
    // Sections at every level (Contour covers the whole mass; the ones not wanted are deleted), then each extruded down.
    if (!c.select({*id}) || !c.run(QStringLiteral("Contour 0,0,%1 0,0,%2 %3").arg(num(levels.front()), num(levels.front() + 1), num(h)))) return;
    const QList<qint64> cut = c.made;
    const QHash<qint64, QJsonObject> rows = c.scene();
    QList<qint64> keep, drop;
    const double tolZ = 1e-6 * std::max(1.0, std::abs(top) + std::abs(bottom));
    for (qint64 k : cut) {
        const QJsonObject r = rows.value(k);
        const double z = r.value(QStringLiteral("min")).toArray().at(2).toDouble();
        bool wanted = isCurve(r.value(QStringLiteral("kind")).toString());
        bool atLevel = false;
        for (double lv : levels) atLevel = atLevel || std::abs(z - lv) <= std::max(tolZ, 1e-6 * h);
        (wanted && atLevel ? keep : drop) << k;
    }
    if (!drop.isEmpty() && (!c.select(drop) || !c.run(QStringLiteral("Delete")))) return;
    if (keep.isEmpty()) {
        c.fail(QStringLiteral("the mass has no closed sections at those levels (is it a closed solid?)"));
        return;
    }
    const bool outlines = a.value(QStringLiteral("keep_outlines")).toBool(false);
    if (!c.select(keep) || !c.run(QStringLiteral("ExtrudeCrv Solid=Yes DeleteInput=%1 Direction 0,0,0 0,0,-1 %2").arg(outlines ? QStringLiteral("No") : QStringLiteral("Yes"), num(t))))
        return;
    const QList<qint64> slabs = c.made;
    if (slabs.isEmpty()) {
        c.fail(QStringLiteral("ExtrudeCrv made no slabs"));
        return;
    }
    // Each slab's area: its volume over its thickness (the top face's area); per level.
    const QHash<qint64, QJsonObject> det = c.details(slabs);
    const QHash<qint64, QJsonObject> after = c.scene();
    std::map<double, std::pair<double, int>> perLevel;
    QStringList open;
    for (qint64 s : slabs) {
        const double z = after.value(s).value(QStringLiteral("max")).toArray().at(2).toDouble();
        double lv = z;
        for (double l : levels)
            if (std::abs(l - z) < 0.01 * h) lv = l;
        const QJsonObject d = det.value(s);
        if (!d.value(QStringLiteral("closed")).toBool()) open << QString::number(s);
        perLevel[lv].first += d.value(QStringLiteral("volume")).toDouble() / t;
        perLevel[lv].second += 1;
    }
    double total = 0, least = 1e300, most = 0;
    int k = 0;
    for (const auto& [z, v] : perLevel) {
        ++k;
        c.results << QStringLiteral("floor %1: top at z %2, area %3%4").arg(k).arg(shown(z), shown(v.first))
                         .arg(v.second > 1 ? QStringLiteral(" (%1 slabs)").arg(v.second) : QString());
        total += v.first, least = std::min(least, v.first), most = std::max(most, v.first);
    }
    QStringList ids;
    for (qint64 s : slabs) ids << QString::number(s);
    c.results.prepend(QStringLiteral("%1 floors, slabs %2 thick hanging below each level, every %3 (ids %4); the mass %5 is kept")
                          .arg(perLevel.size()).arg(shown(t), shown(h), ids.join(QStringLiteral(", "))).arg(*id));
    c.results << QStringLiteral("total floor area %1 (each floor %2 to %3)").arg(shown(total), shown(least), shown(most))
              << QStringLiteral("time: %1 s").arg(shown(timeSince(timer)));
    if (!open.isEmpty()) c.notes << QStringLiteral("slabs %1 are not closed: their outline was not one closed curve").arg(open.join(QStringLiteral(", ")));
}

// ------------------------------------------------------------------------------------------------- panelize, unroll
void opPanelize(Run& c, const QJsonObject& a)
{
    QElapsedTimer timer;
    timer.start();
    const auto id = resolveOne(c, a.value(QStringLiteral("id")), QStringLiteral("id"));
    if (!id) return;
    QStringList opts;
    const QString mode = a.value(QStringLiteral("mode")).toString(QStringLiteral("quad")).toLower();
    static const QHash<QString, QString> modes = {{"quad", "Quad"}, {"planar_quad", "PlanarQuad"}, {"planar", "PlanarQuad"}, {"flat", "PlanarQuad"},
                                                  {"triangle", "Triangle"}, {"tri", "Triangle"}};
    if (!modes.contains(mode)) {
        c.fail(QStringLiteral("mode is quad (curved panels), planar_quad (flat quads) or triangle"));
        return;
    }
    opts << QStringLiteral("Mode=") + modes.value(mode);
    if (a.contains(QStringLiteral("u"))) opts << QStringLiteral("UCount=%1").arg(a.value(QStringLiteral("u")).toInt());
    if (a.contains(QStringLiteral("v"))) opts << QStringLiteral("VCount=%1").arg(a.value(QStringLiteral("v")).toInt());
    if (a.contains(QStringLiteral("size"))) opts << QStringLiteral("Size=") + num(a.value(QStringLiteral("size")).toDouble());
    if (a.contains(QStringLiteral("size_range"))) {
        const QJsonArray r = a.value(QStringLiteral("size_range")).toArray();
        if (r.size() != 2 || !r[0].isDouble() || !r[1].isDouble() || r[0].toDouble() > r[1].toDouble()) {
            c.fail(QStringLiteral("size_range is [least, most], the panels' sides"));
            return;
        }
        opts << QStringLiteral("MinSize=") + num(r[0].toDouble()) << QStringLiteral("MaxSize=") + num(r[1].toDouble());
    }
    if (!a.contains(QStringLiteral("u")) && !a.contains(QStringLiteral("v")) && !a.contains(QStringLiteral("size")) && !a.contains(QStringLiteral("size_range"))) {
        c.fail(QStringLiteral("give the panel size: size=1500, size_range=[1200, 1800], or the counts u= v="));
        return;
    }
    if (a.contains(QStringLiteral("gap"))) opts << QStringLiteral("Gap=") + num(a.value(QStringLiteral("gap")).toDouble());
    if (a.contains(QStringLiteral("type_tolerance"))) opts << QStringLiteral("TypeTolerance=") + num(a.value(QStringLiteral("type_tolerance")).toDouble());
    if (!c.select({*id}) || !c.run(QStringLiteral("Panelize ") + opts.join(QLatin1Char(' ')), true) || !c.finish()) return;
    const QString msg = c.saidLine(QStringLiteral("panels on"));
    if (c.made.isEmpty()) {
        c.fail(msg.isEmpty() ? QStringLiteral("Panelize made no panels") : msg);
        return;
    }
    // The message: "Quad panels on 1 face. panels: 120 quads (12 x 10 cells); sides: ...; ..." one result line each.
    QString body = msg.section(QStringLiteral(". "), 1);
    // "... ; types: 247 (...). Note: ..." : the numbers one a line, the command's notes as notes.
    const int noteAt = body.indexOf(QStringLiteral(" Note: "));
    if (noteAt >= 0) {
        for (const QString& n : body.mid(noteAt + 7).split(QStringLiteral(" Note: "))) c.notes << n.trimmed();
        body = body.left(noteAt);
    }
    if (body.endsWith(QLatin1Char('.'))) body.chop(1);
    for (const QString& part : body.split(QStringLiteral("; "))) c.results << part.trimmed();
    c.results << QStringLiteral("panel ids %1 to %2 (one group); the surface %3 is kept").arg(c.made.front()).arg(c.made.back()).arg(*id)
              << QStringLiteral("time: %1 s").arg(shown(timeSince(timer)));
}

void opUnroll(Run& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return;
    const bool explode = a.value(QStringLiteral("explode")).toBool(false);
    if (!c.select(ids) || !c.run(QStringLiteral("UnrollSrf Explode=%1").arg(explode ? QStringLiteral("Yes") : QStringLiteral("No")), true) || !c.finish()) return;
    const QString msg = c.saidLine(QStringLiteral("unrolled"));
    if (c.made.isEmpty()) {
        c.fail(msg.isEmpty() ? QStringLiteral("UnrollSrf laid nothing flat") : msg);
        return;
    }
    for (const QString& part : msg.split(QStringLiteral(". "))) c.results << part.trimmed();
    c.results << QStringLiteral("flat pieces: ids %1 to %2, in a row to the right of the originals (which stay)").arg(c.made.front()).arg(c.made.back());
}

// ------------------------------------------------------------------------------------------------- blend, match
void opBlend(Run& c, const QJsonObject& a)
{
    const auto from = edgeRef(c, a.value(QStringLiteral("from")), QStringLiteral("from"));
    const auto to = from ? edgeRef(c, a.value(QStringLiteral("to")), QStringLiteral("to")) : std::nullopt;
    if (!to) return;
    QJsonValue cv = a.value(QStringLiteral("continuity"));
    const QJsonArray pair = cv.isArray() ? cv.toArray() : QJsonArray{cv.isUndefined() ? QJsonValue(QStringLiteral("G2")) : cv, cv.isUndefined() ? QJsonValue(QStringLiteral("G2")) : cv};
    QString refused;
    const QString c1 = continuityWord(pair.at(0), refused), c2 = continuityWord(pair.size() > 1 ? pair.at(1) : pair.at(0), refused);
    if (c1.isEmpty() || c2.isEmpty()) {
        c.fail(refused);
        return;
    }
    const QJsonValue bv = a.value(QStringLiteral("bulge"));
    const QJsonArray bulge = bv.isArray() ? bv.toArray() : QJsonArray{bv.isUndefined() ? QJsonValue(1.0) : bv, bv.isUndefined() ? QJsonValue(1.0) : bv};
    const double b1 = bulge.at(0).toDouble(1), b2 = bulge.size() > 1 ? bulge.at(1).toDouble(1) : b1;
    if (!(b1 > 0) || !(b2 > 0)) {
        c.fail(QStringLiteral("bulge is more than 0 (1: the usual; a list [b1, b2] for each side)"));
        return;
    }
    if (!c.run(QStringLiteral("BlendSrf Continuity1=%1 Continuity2=%2 Bulge1=%3 Bulge2=%4").arg(c1, c2, num(b1), num(b2)), true)) return;
    if (!c.give({{"part", *from}}) || !c.give({{"part", *to}}) || !c.finish()) return;
    if (c.made.isEmpty()) {
        c.fail(QStringLiteral("BlendSrf made nothing (%1)").arg(c.said.join(QStringLiteral(" "))));
        return;
    }
    const qint64 s = c.made.front();
    const QJsonObject d = c.details({s}).value(s);
    c.results << QStringLiteral("blend surface: id %1, area %2, %3 to edge %4 of %5 and %6 to edge %7 of %8 (bulge %9)")
                     .arg(s).arg(shown(d.value(QStringLiteral("area")).toDouble()), c1)
                     .arg(from->value(QStringLiteral("edge")).toInt()).arg(from->value(QStringLiteral("id")).toInteger())
                     .arg(c2).arg(to->value(QStringLiteral("edge")).toInt()).arg(to->value(QStringLiteral("id")).toInteger())
                     .arg(num(b1) + (b1 != b2 ? QStringLiteral(" / ") + num(b2) : QString()));
    // Measured: the blend's edges against the two surfaces it bridges.
    QList<qint64> sides{from->value(QStringLiteral("id")).toInteger()};
    if (to->value(QStringLiteral("id")).toInteger() != sides.front()) sides << to->value(QStringLiteral("id")).toInteger();
    c.results << checked(c, {s}, sides, QStringLiteral("continuity"));
}

void opMatch(Run& c, const QJsonObject& a)
{
    const auto edge = edgeRef(c, a.value(QStringLiteral("edge")), QStringLiteral("edge"));
    const auto to = edge ? edgeRef(c, a.value(QStringLiteral("to")), QStringLiteral("to")) : std::nullopt;
    if (!to) return;
    QString refused;
    const QString cw = continuityWord(a.contains(QStringLiteral("continuity")) ? a.value(QStringLiteral("continuity")) : QJsonValue(QStringLiteral("G2")), refused);
    if (cw.isEmpty()) {
        c.fail(refused);
        return;
    }
    if (!c.run(QStringLiteral("MatchSrf Continuity=%1").arg(cw), true)) return;
    if (!c.give({{"part", *edge}}) || !c.give({{"part", *to}})) return;
    if (!c.saidLine(QStringLiteral("too few control points across")).isEmpty()) {
        // A plain surface (2 x 2 points, as SrfPt makes) cannot bend to G1 or G2: rebuilt first with enough rows (cubic,
        // 6 x 6), then matched (said in a note).
        if (!c.give({{"key", "Escape"}}, false)) {
            if (!c.error.contains(QStringLiteral("cancelled"))) return;
            c.error.clear();  // stopped on purpose
        }
        const qint64 sid = edge->value(QStringLiteral("id")).toInteger();
        if (!c.select({sid}) || !c.run(QStringLiteral("Rebuild UDegree=3 VDegree=3 UPointCount=6 VPointCount=6"), true)) return;
        const auto dev = c.saidNumber(QStringLiteral("Maximum deviation"));
        if (!c.finish()) return;
        c.notes << QStringLiteral("surface %1 had too few control points across its edge for %2: rebuilt first (cubic, 6 x 6, deviation %3)")
                       .arg(sid).arg(cw.toLower(), dev ? shown(*dev) : QStringLiteral("?"));
        if (!c.run(QStringLiteral("MatchSrf Continuity=%1").arg(cw), true)) return;
        if (!c.give({{"part", *edge}}) || !c.give({{"part", *to}})) return;
    }
    if (!c.finish()) return;
    QString msg = c.said.join(QLatin1Char(' '));
    c.results << QStringLiteral("surface %1: its edge %2 now meets edge %3 of %4 with %5 continuity")
                     .arg(edge->value(QStringLiteral("id")).toInteger()).arg(edge->value(QStringLiteral("edge")).toInt())
                     .arg(to->value(QStringLiteral("edge")).toInt()).arg(to->value(QStringLiteral("id")).toInteger()).arg(cw.toLower());
    if (!msg.isEmpty()) c.results << QStringLiteral("MatchSrf: ") + msg;
    // Measured: the matched surface against the other one along their edges.
    c.results << checked(c, {edge->value(QStringLiteral("id")).toInteger()}, {to->value(QStringLiteral("id")).toInteger()}, QStringLiteral("continuity"));
}

// ------------------------------------------------------------------------------------------------- rebuild, fair
// Rebuild of one curve or surface: to points= (a number, or [u, v] for a surface), or the fewest within max_deviation.
void rebuildOne(Run& c, qint64 id, const QJsonObject& a, bool surface, double maxDev, bool search)
{
    const int degree = a.value(QStringLiteral("degree")).toInt(3);
    const bool keep = a.value(QStringLiteral("keep")).toBool(false);
    const QJsonValue pv = a.value(QStringLiteral("points"));
    QString line = QStringLiteral("Rebuild DeleteInput=%1").arg(keep ? QStringLiteral("No") : QStringLiteral("Yes"));
    // Batch 34F: a direction with fewer points than the degree needs (points=[4, 2] at degree 3) gets the degree its
    // points allow (points - 1), said in a note; Rebuild itself would refuse it and stay waiting.
    int du = degree, dv = degree;
    if (!search) {
        const int pu = pv.isArray() ? pv.toArray().at(0).toInt() : pv.toInt();
        const int pvv = pv.isArray() ? pv.toArray().at(1).toInt() : pv.toInt();
        if (pu >= 2 && pu <= degree) du = pu - 1;
        if (surface && pvv >= 2 && pvv <= degree) dv = pvv - 1;
        if (du != degree || dv != degree)
            c.notes << QStringLiteral("degree %1 needs at least %2 points a direction: %3 rebuilt with degree %4").arg(degree).arg(degree + 1)
                           .arg(surface ? QStringLiteral("U %1, V %2 points").arg(pu).arg(pvv) : QStringLiteral("%1 points").arg(pu))
                           .arg(surface ? QStringLiteral("%1 x %2").arg(du).arg(dv) : QString::number(du));
    }
    line += surface ? QStringLiteral(" UDegree=%1 VDegree=%2").arg(du).arg(dv) : QStringLiteral(" Degree=%1").arg(du);
    if (!c.select({id})) return;
    QString counts;  // the control points it ends with
    if (!search) {
        counts = pv.isArray() ? QStringLiteral("%1 x %2").arg(pv.toArray().at(0).toInt()).arg(pv.toArray().at(1).toInt()) : QString::number(pv.toInt());
        if (pv.isArray() && surface) line += QStringLiteral(" UPointCount=%1 VPointCount=%2").arg(pv.toArray().at(0).toInt()).arg(pv.toArray().at(1).toInt());
        else line += surface ? QStringLiteral(" UPointCount=%1 VPointCount=%1").arg(pv.toInt()) : QStringLiteral(" PointCount=%1").arg(pv.toInt());
        if (!c.run(line, true)) return;
    } else {
        // The fewest points (both ways for a surface) within max_deviation: tried with the command open, its answer
        // says the deviation each time; Enter keeps the last.
        std::vector<int> within, over;
        const int start = std::max(degree + 1, 4);
        int n = start;
        counts = QString::number(n);
        if (!c.run(line + QStringLiteral(" %1").arg(n), true)) return;
        for (int guard = 0; guard < 16 && c.ok(); ++guard) {
            const auto dev = c.saidNumber(QStringLiteral("Maximum deviation"));
            if (!dev) {
                c.fail(QStringLiteral("Rebuild did not say its deviation"));
                return;
            }
            (*dev <= maxDev ? within : over).push_back(n);
            int next = dn::intent::nextPointCount(start, 200, within, over);
            if (next == 0) {
                const int best = within.empty() ? 200 : *std::min_element(within.begin(), within.end());
                if (best != n && !c.give({{"text", QString::number(best)}})) return;
                counts = QString::number(best);
                break;
            }
            n = next;
            counts = QString::number(n);
            if (!c.give({{"text", QString::number(n)}})) return;
        }
    }
    const auto dev = c.saidNumber(QStringLiteral("Maximum deviation"));
    if (!c.finish()) return;
    const QString done = c.saidLine(QStringLiteral("rebuilt"));
    c.results << QStringLiteral("%1 %2: %3 control points%4, degree %5%6: %7").arg(surface ? QStringLiteral("surface") : QStringLiteral("curve")).arg(id)
                     .arg(counts, surface && !counts.contains(QLatin1Char('x')) ? QStringLiteral(" each way") : QString()).arg(degree)
                     .arg(search ? QStringLiteral(" (the fewest within %1)").arg(shown(maxDev)) : QString(), done.isEmpty() ? QStringLiteral("rebuilt") : done);
    if (dev && search && *dev > maxDev) c.notes << QStringLiteral("even 200 points deviate %1, more than max_deviation %2").arg(shown(*dev), shown(maxDev));
}

// What an object is for rebuild / fair: "curve", "surface" (one face) or an error.
QString kindFor(Run& c, qint64 id, const QJsonObject& d)
{
    const QString kind = d.value(QStringLiteral("kind")).toString();
    if (isCurve(kind)) return QStringLiteral("curve");
    if (d.value(QStringLiteral("faces")).toInt() == 1) return QStringLiteral("surface");
    c.fail(d.value(QStringLiteral("faces")).toInt() > 1
               ? QStringLiteral("object %1 is a polysurface (%2 faces): rebuild its faces one at a time (ExtractSrf takes one out)").arg(id).arg(d.value(QStringLiteral("faces")).toInt())
               : QStringLiteral("object %1 is not a curve or surface (%2)").arg(id).arg(kind));
    return {};
}

void opRebuild(Run& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return;
    const bool search = a.contains(QStringLiteral("max_deviation"));
    if (!search && !a.contains(QStringLiteral("points"))) {
        c.fail(QStringLiteral("give points= (a count, or [u, v] for a surface) or max_deviation= (the fewest points within it)"));
        return;
    }
    const QHash<qint64, QJsonObject> det = c.details(ids);
    for (qint64 id : ids) {
        const QString kind = kindFor(c, id, det.value(id));
        if (!c.ok()) return;
        rebuildOne(c, id, a, kind == u"surface", a.value(QStringLiteral("max_deviation")).toDouble(), search);
    }
}

void opFair(Run& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return;
    const double tol = a.value(QStringLiteral("tolerance")).toDouble(0);
    if (!(tol > 0)) {
        c.fail(QStringLiteral("give tolerance= how far the curve or surface may move"));
        return;
    }
    const QHash<qint64, QJsonObject> det = c.details(ids);
    // Batch 35: check fairness before and after (inflections, variation), the same numbers check gives.
    const QStringList before = checked(c, ids, {}, QStringLiteral("fairness"));
    struct After {
        Run& c;
        const QList<qint64>& ids;
        const QStringList& before;
        ~After()
        {
            if (!c.ok()) return;
            QList<qint64> now;
            const QHash<qint64, QJsonObject> there = c.details(ids + c.made);
            for (qint64 i : ids + c.made)
                if (there.contains(i) && !now.contains(i)) now << i;
            for (const QString& b : before) c.results << QStringLiteral("before: ") + b;
            for (const QString& l : checked(c, now, {}, QStringLiteral("fairness"))) c.results << QStringLiteral("after: ") + l;
        }
    } after{c, ids, before};
    QList<qint64> curves;
    for (qint64 id : ids) {
        const QString kind = kindFor(c, id, det.value(id));
        if (!c.ok()) return;
        if (kind == u"curve") curves << id;
        else {
            // A surface: rebuilt with the fewest control points within the tolerance (fewer points, fewer waves).
            rebuildOne(c, id, a, true, tol, true);
            c.notes << QStringLiteral("surface %1 faired by rebuilding it with the fewest control points within %2 (no surface Fair command yet)").arg(id).arg(shown(tol));
        }
    }
    if (curves.isEmpty() || !c.ok()) return;
    QString ends = QStringLiteral("Tangency");
    if (a.contains(QStringLiteral("keep_ends"))) {
        QString refused;
        ends = continuityWord(a.value(QStringLiteral("keep_ends")), refused);
        if (ends.isEmpty()) {
            c.fail(QStringLiteral("keep_ends: ") + refused);
            return;
        }
    }
    const bool keep = a.value(QStringLiteral("keep")).toBool(false);
    if (!c.select(curves) || !c.run(QStringLiteral("Fair Tolerance=%1 KeepEnds=%2 DeleteInput=%3").arg(num(tol), ends, keep ? QStringLiteral("No") : QStringLiteral("Yes")), true) ||
        !c.finish())
        return;
    for (const QString& s : c.said)
        if (!s.startsWith(QStringLiteral("  typed")) && !s.startsWith(QStringLiteral("Fair"))) c.results << s;
}


// ------------------------------------------------------------------------------------------------- card 59B: flowing forms
// The 59B commands each end with one message line starting with their name ("FlowLoft: ..."): its sentences become the
// result lines, the quality check ("Check: ...") its own line.
void flowResults(Run& c, const QString& command)
{
    const QString msg = c.saidLine(command + QStringLiteral(":"));
    if (msg.isEmpty()) return;
    QString body = msg.mid(command.size() + 1).trimmed();
    QString check;
    if (const int at = body.indexOf(QStringLiteral("Check: ")); at >= 0) check = body.mid(at), body = body.left(at).trimmed();
    for (const QString& part : body.split(QStringLiteral("; ")))
        if (!part.trimmed().isEmpty()) c.results << part.trimmed();
    if (!check.isEmpty()) c.results << check;
}
// The 59B command's refusal ("not handed over: ...") as the intent's error.
bool flowRan(Run& c, const QString& command)
{
    if (!c.ok()) return false;
    if (c.made.isEmpty()) {
        const QString msg = c.saidLine(command + QStringLiteral(":"));
        return c.fail(msg.isEmpty() ? QStringLiteral("%1 made nothing").arg(command) : msg);
    }
    flowResults(c, command);
    return true;
}
QString optNum(const QJsonObject& a, const char* arg, const char* option)
{
    return a.contains(QLatin1String(arg)) ? QStringLiteral(" %1=%2").arg(QLatin1String(option), num(a.value(QLatin1String(arg)).toDouble())) : QString();
}
QString optBool(const QJsonObject& a, const char* arg, const char* option)
{
    return a.contains(QLatin1String(arg)) ? QStringLiteral(" %1=%2").arg(QLatin1String(option), a.value(QLatin1String(arg)).toBool() ? QStringLiteral("Yes") : QStringLiteral("No")) : QString();
}

void opFlowLoft(Run& c, const QJsonObject& a)
{
    const QList<qint64> sections = resolveList(c, a.value(QStringLiteral("sections")), QStringLiteral("sections"));
    if (!c.ok()) return;
    if (sections.size() < 2) {
        c.fail(QStringLiteral("sections: two or more curves (ids or names), bottom to top or in any order"));
        return;
    }
    const QString line = QStringLiteral("FlowLoft") + optNum(a, "points", "Points") + optNum(a, "max_deviation", "MaxDeviation") + optBool(a, "cap", "Cap") +
                         optNum(a, "min_radius", "MinRadius");
    if (!c.select(sections) || !c.run(line, true) || !c.finish()) return;
    flowRan(c, QStringLiteral("FlowLoft"));
}

void opFlowBlob(Run& c, const QJsonObject& a)
{
    QList<qint64> ids;
    if (a.contains(QStringLiteral("blocks"))) {
        // Boxes made first ({"min": [x, y, z], "max": [x, y, z]}), then taken in (and deleted) by FlowBlob.
        for (const auto& v : a.value(QStringLiteral("blocks")).toArray()) {
            const QJsonObject b = v.toObject();
            const auto mn = pointOf(b.value(QStringLiteral("min"))), mx = pointOf(b.value(QStringLiteral("max")));
            if (!mn || !mx || (*mx)[0] <= (*mn)[0] || (*mx)[1] <= (*mn)[1] || (*mx)[2] <= (*mn)[2]) {
                c.fail(QStringLiteral("blocks: each {\"min\": [x, y, z], \"max\": [x, y, z]} with max above min each way"));
                return;
            }
            const std::array<double, 3> top{(*mx)[0], (*mx)[1], (*mn)[2]};
            if (!c.run(QStringLiteral("Box %1 %2 %3").arg(pt(*mn), pt(top), num((*mx)[2] - (*mn)[2])))) return;
            ids << c.made;
        }
    }
    if (a.contains(QStringLiteral("ids")) || a.contains(QStringLiteral("id"))) ids << resolveIds(c, a);
    if (!c.ok()) return;
    if (ids.isEmpty()) {
        c.fail(QStringLiteral("give the blocks: blocks=[{\"min\": [x, y, z], \"max\": [x, y, z]}, ...] or ids= of boxes"));
        return;
    }
    const bool made = a.contains(QStringLiteral("blocks"));
    const QString line = QStringLiteral("FlowBlob") + optNum(a, "segments", "Segments") + optBool(a, "fit_size", "FitSize") +
                         (made ? QStringLiteral(" DeleteInput=Yes") : QString()) + optNum(a, "min_radius", "MinRadius");
    if (!c.select(ids) || !c.run(line, true) || !c.finish()) return;
    flowRan(c, QStringLiteral("FlowBlob"));
}

void opRibbon(Run& c, const QJsonObject& a)
{
    std::optional<qint64> curve;
    if (a.contains(QStringLiteral("points"))) {
        // A centre curve through the points first (InterpCrv).
        const QJsonArray pts = a.value(QStringLiteral("points")).toArray();
        if (pts.size() < 2) {
            c.fail(QStringLiteral("points: two or more [x, y, z] the centre curve passes through (ground, up the wall, over the roof ...)"));
            return;
        }
        if (!c.run(QStringLiteral("InterpCrv"), true)) return;
        for (const auto& v : pts) {
            const auto p = pointOf(v);
            if (!p) {
                c.fail(QStringLiteral("points: each [x, y, z]"));
                return;
            }
            if (!c.give({{"text", pt(*p)}})) return;
        }
        if (!c.give({{"key", "Enter"}}, false) || c.made.isEmpty()) {
            if (c.ok()) c.fail(QStringLiteral("InterpCrv made no curve"));
            return;
        }
        curve = c.made.front();
    } else {
        curve = resolveOne(c, a.value(QStringLiteral("id")), QStringLiteral("id"));
    }
    if (!curve) return;
    if (!a.contains(QStringLiteral("width"))) {
        c.fail(QStringLiteral("width: the band's width (model units)"));
        return;
    }
    const QString line = QStringLiteral("FlowRibbon") + optNum(a, "width", "Width") + optNum(a, "end_width", "EndWidth") + optNum(a, "thickness", "Thickness") +
                         optNum(a, "twist", "Twist") + optNum(a, "min_radius", "MinRadius");
    if (!c.select({*curve}) || !c.run(line, true) || !c.finish()) return;
    flowRan(c, QStringLiteral("FlowRibbon"));
}

void opShellRoof(Run& c, const QJsonObject& a)
{
    std::optional<qint64> form;
    if (a.contains(QStringLiteral("id"))) {
        form = resolveOne(c, a.value(QStringLiteral("id")), QStringLiteral("id"));
        if (!form) return;
    }
    const QJsonArray sup = a.value(QStringLiteral("supports")).toArray();
    if (!form && sup.size() < 3) {
        c.fail(QStringLiteral("supports: three or more [x, y, z] (or id= a form to nudge)"));
        return;
    }
    QString line = QStringLiteral("ShellRoof") + optNum(a, "height", "Height") + optNum(a, "edge_rise", "EdgeRise") + optNum(a, "nudge", "Nudge") +
                   optNum(a, "thickness", "Thickness") + optNum(a, "density", "Density") + optNum(a, "min_radius", "MinRadius");
    if (form) {
        if (!c.select({*form})) return;
    } else if (!c.select({})) {
        return;
    }
    if (!c.run(line, true)) return;
    for (const auto& v : sup) {
        const auto p = pointOf(v);
        if (!p) {
            c.fail(QStringLiteral("supports: each [x, y, z]"));
            return;
        }
        if (!c.give({{"text", pt(*p)}})) return;
    }
    if (!c.finish()) return;
    flowRan(c, QStringLiteral("ShellRoof"));
}

void opRuled(Run& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return;
    if (ids.size() != 2) {
        c.fail(QStringLiteral("ids: the two curves"));
        return;
    }
    if (!c.select(ids) || !c.run(QStringLiteral("RuledSrf"), true) || !c.finish()) return;
    flowRan(c, QStringLiteral("RuledSrf"));
}

void opCrumple(Run& c, const QJsonObject& a)
{
    const auto id = resolveOne(c, a.value(QStringLiteral("id")), QStringLiteral("id"));
    if (!id) return;
    const QString line = QStringLiteral("Crumple") + optNum(a, "amount", "Amount") + optNum(a, "size", "Size") + optNum(a, "bend_limit", "BendLimit") +
                         optNum(a, "gap", "Gap") + optNum(a, "seed", "Seed");
    if (!c.select({*id}) || !c.run(line, true) || !c.finish()) return;
    if (!flowRan(c, QStringLiteral("Crumple"))) return;
    c.results << QStringLiteral("panel ids %1 to %2 (one group); the form %3 stays").arg(c.made.front()).arg(c.made.back()).arg(*id);
}

void opPlanarize(Run& c, const QJsonObject& a)
{
    const auto id = resolveOne(c, a.value(QStringLiteral("id")), QStringLiteral("id"));
    if (!id) return;
    QString mode;
    if (a.contains(QStringLiteral("mode"))) {
        const QString m = a.value(QStringLiteral("mode")).toString().toLower();
        if (m == u"auto") mode = QStringLiteral(" Mode=Auto");
        else if (m == u"quad" || m == u"planar_quad") mode = QStringLiteral(" Mode=Quad");
        else if (m == u"triangle") mode = QStringLiteral(" Mode=Triangle");
        else {
            c.fail(QStringLiteral("mode is auto (planar quads, folded where they cannot be flat), quad or triangle"));
            return;
        }
    }
    const QString line = QStringLiteral("Planarize") + mode + optNum(a, "size", "Size") + optNum(a, "tolerance", "Tolerance");
    if (!c.select({*id}) || !c.run(line, true) || !c.finish()) return;
    if (!flowRan(c, QStringLiteral("Planarize"))) return;
    c.results << QStringLiteral("panel ids %1 to %2 (one group); the surface %3 stays").arg(c.made.front()).arg(c.made.back()).arg(*id);
}

void opFlowCheck(Run& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return;
    if (!c.select(ids) || !c.run(QStringLiteral("FlowCheck") + optNum(a, "min_radius", "MinRadius"), true) || !c.finish()) return;
    const QString msg = c.saidLine(QStringLiteral("FlowCheck:"));
    if (msg.isEmpty()) {
        c.fail(QStringLiteral("FlowCheck said nothing"));
        return;
    }
    for (const QString& part : msg.mid(10).split(QStringLiteral(" Object ")))
        if (!part.trimmed().isEmpty()) c.results << (part.startsWith(QLatin1Char(' ')) || part.at(0).isDigit() ? QStringLiteral("object ") + part.trimmed() : part.trimmed());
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
        {"envelope", opEnvelope, {"sections", "path", "closed", "cap", "style", "continuity", "points", "max_deviation", "top_point", "bottom_point"},
         "A continuous building shell through section curves (bottom to top): Loft (with path=: one or two sections are swept "
         "along it with Sweep1, three or more are lofted in order into one smooth face), then Cap of its flat ends (cap=true, the default unless closed): a closed solid. continuity=G2 (default) rebuilds "
         "sections that are chains of pieces (lines and blends joined) as single cubic curves with as many control points each "
         "(points=, or the fewest within max_deviation=, default 0.001 % of the longest section; a note says how far they moved) so the side is one smooth G2 surface and stays light; G1 lofts them as "
         "they are. top_point= / bottom_point= [x,y,z] end the loft at a point. style= normal (through every section), loose (through the "
         "first and last only: the inner sections pull it like control points, smoother, and the answer says how far it lies off them), "
         "tight, straight. Answers "
         "the shell's id, closed or not, volume, faces, the rebuild's deviation and the time taken.",
         R"({"op": "envelope", "sections": [1, 2, 3], "path": 4})",
         "The three sections along path 4 lofted into one smooth surface, its flat ends capped: a closed shell."},
        {"floors", opFloors, {"id", "height", "thickness", "first", "last", "count", "keep_outlines"},
         "Floor slabs cut from a mass (a closed solid, kept as it is): its sections every height= (storey height) from first= "
         "(default the bottom + height) up to last= (or count= floors), each extruded down thickness= (default 0.075 x height) "
         "into a closed slab. Contour + ExtrudeCrv: seconds, not a Boolean. Answers every floor's level and area and the total.",
         R"({"op": "floors", "id": 6, "height": 4000, "thickness": 300})",
         "Slabs 300 thick with their tops at 4000, 8000 ... inside mass 6; each floor's area."},
        {"panelize", opPanelize, {"id", "mode", "u", "v", "size", "size_range", "gap", "type_tolerance"},
         "A surface (or each face of a polysurface) divided into panels: mode=quad (curved patches of the surface), planar_quad "
         "(flat quads: the corners moved as little as will make every quad flat, neighbours still sharing corners) or triangle "
         "(two flat triangles a cell). size= the side wanted, or size_range=[least, most], or u= v= the cell counts; gap= the "
         "joint between panels. The grid follows the surface's length, so the cells are about equal. Answers the panel count, "
         "the sides' and areas' range, the warp (max and mean: how far a quad's corners are from one plane), the flat cut "
         "sizes and how many panel types (panels the same within type_tolerance). Panelize; the panels are grouped.",
         R"({"op": "panelize", "id": 5, "mode": "planar_quad", "size_range": [1200, 1800], "gap": 20})",
         "Surface 5 in flat quad panels with sides 1200 to 1800 and 20 joints; their count, warp and types."},
        {"unroll", opUnroll, {"id", "ids", "explode"},
         "Panels or developable strips laid out flat (UnrollSrf), in a row to the right of the originals (which stay); "
         "answers each piece's cut size (the smallest rectangle round it) and how much a piece that is not developable "
         "was stretched. explode=true lays each face of a polysurface apart.",
         R"({"op": "unroll", "ids": [7]})", "Surface 7 laid flat; its cut size."},
        {"blend", opBlend, {"from", "to", "continuity", "bulge"},
         "A surface bridging two open surface edges (BlendSrf): from={id, edge} to={id, edge} (list_edges), continuity= G0, "
         "G1 or G2 (both sides, or [c1, c2]), bulge= how far it swells out at each side (1 the usual; or [b1, b2]).",
         R"({"op": "blend", "from": {"id": 7, "edge": 1}, "to": {"id": 8, "edge": 3}, "continuity": "G2"})",
         "A G2 blend surface from edge 1 of surface 7 to edge 3 of surface 8."},
        {"match", opMatch, {"edge", "to", "continuity"},
         "Changes a surface so its edge meets another surface's edge with G0, G1 or G2 (default) continuity (MatchSrf): "
         "edge={id, edge} the one that changes, to={id, edge} the one it meets (which stays).",
         R"({"op": "match", "edge": {"id": 8, "edge": 3}, "to": {"id": 7, "edge": 1}, "continuity": "G2"})",
         "Surface 8 reshaped so its edge 3 meets edge 1 of surface 7 curvature-continuously."},
        {"rebuild", opRebuild, {"id", "ids", "points", "degree", "max_deviation", "keep"},
         "Curves or surfaces remade with points= control points (a surface: one count both ways, or [u, v]) and degree= "
         "(default 3), or with the fewest points that keep within max_deviation= of the original (tried one count after "
         "another; the answer says the deviation). keep=true leaves the original and adds the rebuilt copy. Rebuild.",
         R"({"op": "rebuild", "id": 5, "max_deviation": 5})", "Surface 5 rebuilt with the fewest control points within 5 of it."},
        {"fair", opFair, {"id", "ids", "tolerance", "keep_ends", "keep"},
         "Curves smoothed so their curvature changes direction fewer times, moving no more than tolerance= (Fair; keep_ends= "
         "G0, G1 or G2 held at the ends, default G1); the answer gives the changes of direction before and after. A surface is "
         "faired by rebuilding it with the fewest control points within the tolerance.",
         R"({"op": "fair", "id": 9, "tolerance": 300})", "Curve 9 faired: it moves at most 300."},
        // Card 59B: flowing forms, shells and sheets (docs/commands/batch59_curved_architecture.md).
        {"flow_loft", opFlowLoft, {"sections", "points", "max_deviation", "cap", "min_radius"},
         "A flowing form through a few sections or plan curves (any order: put in order along them; any structure: lines and arcs "
         "chained, ellipses, reversed, seams elsewhere): each rebuilt to one structure (the same cubic, points= control points or "
         "the fewest within max_deviation=), directions and seams lined up, skinned into one face curvature-continuous (C2) across "
         "them, its flat ends capped (cap=false: open). FlowLoft. Checked before it is handed over (faces, continuity, "
         "self-intersection, smallest radius against min_radius=, default 0.5 % of its size): a form that crosses itself is refused "
         "with where; tight places are marked.",
         R"({"op": "flow_loft", "sections": [1, 2, 3, 4]})",
         "Four plan curves at their heights skinned into one smooth closed mass; the answer gives the rebuild, the check and its smallest radius."},
        {"flow_blob", opFlowBlob, {"blocks", "ids", "segments", "fit_size", "min_radius"},
         "A few overlapping blocks to one SubD mass that keeps their size (subd_from_blocks' cage shrank a block's smooth surface to "
         "about 84 % and bulged at concave corners): the limit surface fitted to the blocks with their convex edges rounded, the "
         "concave corners filled without passing the blocks. blocks=[{\"min\": [x, y, z], \"max\": [x, y, z]}, ...] (made as boxes "
         "and taken in) or ids= of boxes and upright cylinders. segments= faces along each side (default 2). FlowBlob. The answer "
         "says the size kept each way and how far it lies past the blocks.",
         R"({"op": "flow_blob", "blocks": [{"min": [0, 0, 0], "max": [40000, 14000, 10000]}, {"min": [26000, 0, 0], "max": [40000, 36000, 10000]}]})",
         "An L of two blocks as one soft SubD mass at their size."},
        {"ribbon", opRibbon, {"id", "points", "width", "end_width", "thickness", "twist", "min_radius"},
         "One continuous band from the ground up a wall and over as a roof (and down again): a centre curve (id=, or points= it "
         "passes through, made with InterpCrv), width= across it (end_width= at its end, eased), thickness= (0: a surface; else a "
         "closed solid), twist= degrees along it. Framed so it does not turn about the curve (level across where the curve runs "
         "level), its edges cubic: one face. FlowRibbon; checked before it is handed over.",
         R"({"op": "ribbon", "points": [[0, 0, 0], [12000, 0, 200], [20000, 0, 4000], [22000, 0, 9000], [30000, 0, 12000], [42000, 0, 10000], [50000, 0, 4000], [56000, 0, 0]], "width": 10000, "end_width": 16000, "thickness": 400})",
         "A 400 thick band 10 to 16 m wide rising from the ground into a wall, over as a roof and down again."},
        {"shell_roof", opShellRoof, {"supports", "id", "height", "edge_rise", "nudge", "thickness", "density", "min_radius"},
         "A thin shell roof on three or more support points (supports=[[x, y, z], ...]) and height= above them: edges arching up "
         "between the supports (edge_rise= % of the height, default 30), the middle swelling to the height, then moved nudge= % "
         "(default 50) toward the compression-only form found on the same supports (52B's force-density net). Or id= a form "
         "(kept as it is) to nudge into a new surface. thickness= makes a solid. The answer gives the deviation from the "
         "compression-only form before and after (90 % of the area within, as a share of the rise). ShellRoof. Concept only.",
         R"({"op": "shell_roof", "supports": [[0, 0, 0], [30000, 0, 0], [30000, 26000, 0], [0, 26000, 0]], "height": 8000, "nudge": 60, "thickness": 150})",
         "A 150 thick shell on four corner supports, 8 m high, 60 % of the way to its compression-only form."},
        {"ruled", opRuled, {"ids"},
         "The ruled surface between two curves (RuledSrf: the second turned round and its seam moved to line up); says whether it "
         "is developable (unrolls flat) or how far its normal turns along a ruling.",
         R"({"op": "ruled", "ids": [5, 6]})", "A ruled sheet between curves 5 and 6, developable or not."},
        {"crumple", opCrumple, {"id", "amount", "size", "bend_limit", "gap", "seed"},
         "A rough form (surface, polysurface or SubD) skinned with the panels of a crumpled metal sheet: amount= % crumpled "
         "(creases and billows up to about half a panel deep at 100), size= the panel side, each panel a ruled quad when it can "
         "be cold bent (its corners within bend_limit= %, default 1.5, of its diagonal off flat) or folded along a diagonal into "
         "two flat triangles. Coloured and layered by kind (Flow panels::Bendable / ::Fold / ::Flat); the form stays. Crumple.",
         R"({"op": "crumple", "id": 7, "amount": 70, "size": 3000})", "Form 7 skinned with 3 m crumpled panels; how many bend cold and how many fold."},
        {"planarize", opPlanarize, {"id", "mode", "size", "tolerance"},
         "A curved surface as flat panels about size=: mode=auto (planar quads where the corners can be moved within tolerance= of "
         "one plane, folded into two triangles where they cannot), quad (every quad flattened, the gaps said) or triangle. Says "
         "how many of each and the largest deviation from the surface (and where). Planarize; the surface stays.",
         R"({"op": "planarize", "id": 8, "size": 3000})", "Surface 8 as 3 m flat panels, planar quads where they exist; the largest deviation."},
        {"flow_check", opFlowCheck, {"id", "ids", "min_radius"},
         "The 59B quality guard on any surfaces, polysurfaces or SubD: faces, continuity inside the faces, whether it crosses "
         "itself (and where), the smallest radius of curvature and the places tighter than min_radius= (marked with dots on Flow "
         "check::Tight). FlowCheck.",
         R"({"op": "flow_check", "id": 5})", "Surface 5 checked: one face? G2? crossing itself? its tightest bend."},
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
    QJsonObject num3{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}};
    QJsonObject ref{{"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "string"}}}}};
    QJsonObject edge{{"type", "object"},
                     {"properties", QJsonObject{{"id", ref}, {"edge", prop("integer", QStringLiteral("The edge's number (list_edges)."))}}},
                     {"required", QJsonArray{"id", "edge"}}};
    QJsonObject from = edge, to = edge, edgeArg = edge;
    from["description"] = QStringLiteral("blend: the first surface edge, {\"id\": 1, \"edge\": 2}.");
    to["description"] = QStringLiteral("blend: the second edge. match: the edge met (it stays). {\"id\": 2, \"edge\": 0}.");
    edgeArg["description"] = QStringLiteral("match: the surface edge that changes, {\"id\": 2, \"edge\": 3}.");
    QJsonObject sections{{"type", "array"}, {"items", ref}, {"description", QStringLiteral("envelope: the section curves (ids or names), bottom to top.")}};
    QJsonObject path = ref;
    path["description"] = QStringLiteral("envelope: a rail curve the sections are swept along (Sweep1).");
    QJsonObject cont{{"description", QStringLiteral("envelope: G1 or G2 (default) along the shell. blend: G0, G1, G2, or [c1, c2]. match: G0, G1, G2 (default).")},
                     {"anyOf", QJsonArray{QJsonObject{{"type", "string"}}, QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}}}}};
    QJsonObject bulge{{"description", QStringLiteral("blend: how far it swells at each side (1 the usual), or [b1, b2].")},
                      {"anyOf", QJsonArray{QJsonObject{{"type", "number"}}, QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}}}}};
    QJsonObject points{{"description", QStringLiteral("rebuild: control points (a surface: both ways, or [u, v]). envelope, flow_loft: rebuild the sections to this many. ribbon: the centre curve's points [[x, y, z], ...].")},
                       {"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}},
                                            QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}}}}}}};
    QJsonObject range{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", 2}, {"maxItems", 2},
                      {"description", QStringLiteral("panelize: [least, most] the panels' sides should keep to.")}};
    QJsonObject top = num3, bottomP = num3;
    top["description"] = QStringLiteral("envelope: end the loft at this point [x, y, z] (a dome-like top).");
    bottomP["description"] = QStringLiteral("envelope: start the loft at this point.");
    return QJsonObject{
        {"sections", sections},
        {"path", path},
        {"closed", prop("boolean", QStringLiteral("envelope: loft the sections round into a closed loop (no caps)."))},
        {"cap", prop("boolean", QStringLiteral("envelope: cap the flat ends into a closed solid (default true unless closed)."))},
        {"style", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"normal", "loose", "tight", "straight", "uniform"}}, {"description", QStringLiteral("envelope: the loft's style: normal passes through every section; loose only through the first and last (the inner ones pull it like control points: smoother, one face, off them by the distance the answer gives); tight hugs the sections; straight is ruled between them.")}}},
        {"continuity", cont},
        {"points", points},
        {"max_deviation", prop("number", QStringLiteral("envelope, rebuild: the most a rebuilt curve or surface may move from the original."))},
        {"top_point", top},
        {"bottom_point", bottomP},
        {"height", prop("number", QStringLiteral("floors: the storey height, floor to floor."))},
        {"thickness", prop("number", QStringLiteral("floors: the slab thickness (default 0.075 x height)."))},
        {"first", prop("number", QStringLiteral("floors: the z of the first slab's top (default the mass's bottom + height)."))},
        {"last", prop("number", QStringLiteral("floors: the z of the last slab's top."))},
        {"count", prop("integer", QStringLiteral("floors: at most this many floors."))},
        {"keep_outlines", prop("boolean", QStringLiteral("floors: keep the section curves too."))},
        {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"quad", "planar_quad", "triangle", "auto"}}, {"description", QStringLiteral("panelize: curved quads, flat quads or flat triangles. planarize: auto (planar quads, folded where they cannot be flat; default), quad or triangle.")}}},
        {"u", prop("integer", QStringLiteral("panelize: cells along the surface's u."))},
        {"v", prop("integer", QStringLiteral("panelize: cells along v."))},
        {"size", prop("number", QStringLiteral("panelize: the panels' side."))},
        {"size_range", range},
        {"gap", prop("number", QStringLiteral("panelize: the joint between panels."))},
        {"type_tolerance", prop("number", QStringLiteral("panelize: panels the same within this are one type."))},
        {"explode", prop("boolean", QStringLiteral("unroll: lay each face apart."))},
        {"from", from},
        {"to", to},
        {"edge", edgeArg},
        {"bulge", bulge},
        {"degree", prop("integer", QStringLiteral("rebuild: the degree (default 3)."))},
        {"keep", prop("boolean", QStringLiteral("rebuild, fair: keep the original and add the new copy."))},
        {"tolerance", prop("number", QStringLiteral("fair: how far it may move."))},
        {"keep_ends", prop("string", QStringLiteral("fair: G0, G1 (default) or G2 held at the curve's ends."))},
        // Card 59B.
        {"min_radius", prop("number", QStringLiteral("flow_loft, flow_blob, ribbon, shell_roof, flow_check: the smallest radius of curvature allowed (places tighter are marked; default 0.5 % of the size)."))},
        {"fit_size", prop("boolean", QStringLiteral("flow_blob: fit the smooth surface out to the blocks' size (default true)."))},
        {"width", prop("number", QStringLiteral("ribbon: the band's width."))},
        {"end_width", prop("number", QStringLiteral("ribbon: the width at its end (eased from width)."))},
        {"twist", prop("number", QStringLiteral("ribbon: degrees the band turns along the curve."))},
        {"supports", QJsonObject{{"type", "array"}, {"items", num3}, {"description", QStringLiteral("shell_roof: the support points [[x, y, z], ...] (three or more).")}}},
        {"edge_rise", prop("number", QStringLiteral("shell_roof: % of the height the edges arch up between supports (default 30)."))},
        {"nudge", prop("number", QStringLiteral("shell_roof: % of the way toward the compression-only form (default 50)."))},
        {"density", prop("integer", QStringLiteral("shell_roof: the funicular net's points (default 700)."))},
        {"amount", prop("number", QStringLiteral("crumple: % crumpled (default 50)."))},
        {"bend_limit", prop("number", QStringLiteral("crumple: % of a panel's diagonal its corners may be off flat to bend cold (default 1.5)."))},
        {"seed", prop("integer", QStringLiteral("crumple: another seed, another crumple."))},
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
    "\n\nFree-form buildings: intent op=envelope sections=[1, 2, 3] (path=4 to sweep) makes a closed smooth shell (Loft or "
    "Sweep1, then Cap; chained sections rebuilt so it stays G2 and light); op=floors id=MASS height=4000 cuts slabs and "
    "gives each floor's area (seconds; the mass stays); op=panelize id=SRF mode=planar_quad size_range=[1200, 1800] "
    "gap=20 gives panels with their warp and how many types; op=unroll lays panels flat with cut sizes; op=blend / "
    "op=match join surface edges G1 or G2; op=rebuild max_deviation= and op=fair make curves and surfaces lighter and "
    "smoother. Cylinder DirectionConstraint=None takes the axis's other end as a point (a barrel vault lying down). "
    "Curved architecture (59B): op=flow_loft sections=[...] skins a few plan curves into one smooth mass; op=flow_blob "
    "blocks=[...] makes a soft SubD mass at the blocks' size; op=ribbon points=[...] width= thickness= a band from the ground "
    "over the roof; op=shell_roof supports=[...] height= a thin shell nudged toward its compression-only form; op=crumple "
    "and op=planarize make crumpled or flat panels from a form; op=flow_check checks any surface (each generator checks "
    "itself first and refuses a surface that crosses itself).";

QStringList opsForQuery(const QString& query)
{
    QStringList out;
    for (const std::string& s : dn::intent::freeformOpsForQuery(query.toStdString())) out << QString::fromStdString(s);
    return out;
}

}  // namespace dnmcp::freeform
