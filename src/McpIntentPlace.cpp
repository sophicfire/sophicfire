// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 33B (docs/commands/ai_native_intents.md): MCP's `intent` tool, the placement ops (see McpIntentPlace.h).
// The answers are English, for the AI client (as the bridge's other answers).
#include "McpIntentPlace.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <vector>

#include <QHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

#include "core/IntentPlace.h"

namespace dnmcp {
namespace {

namespace I = dn::intent;
using P = ON_3dPoint;
using V = ON_3dVector;

constexpr double kTol = 1e-3;  // lengths in the model's units: a placement within this is done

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

std::optional<P> pointOf(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() != 3) return std::nullopt;
    for (const auto& x : a)
        if (!x.isDouble()) return std::nullopt;
    return P(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble());
}

// A direction: "x", "-y", "z" ... or [x, y, z].
std::optional<V> directionOf(const QJsonValue& v)
{
    if (v.isString()) return I::axisWord(v.toString().toStdString());
    if (auto p = pointOf(v)) {
        V d(p->x, p->y, p->z);
        if (d.Unitize()) return d;
    }
    return std::nullopt;
}

QString num(double v) { return QString::fromStdString(I::numberText(v)); }
QString pt(const P& p) { return QString::fromStdString(I::pointText(p)); }
QString vec(const V& v) { return pt(P(v.x, v.y, v.z)); }

struct Box {
    P min, max;
    P centre() const { return 0.5 * (min + max); }
    I::Span span(int axis) const { return {min[axis], max[axis]}; }
    double diagonal() const { return min.DistanceTo(max); }
};

std::optional<Box> boxOf(const QJsonObject& row)
{
    auto mn = pointOf(row.value(QStringLiteral("min"))), mx = pointOf(row.value(QStringLiteral("max")));
    if (!mn || !mx) return std::nullopt;
    return Box{*mn, *mx};
}

QString idList(const QList<qint64>& ids)
{
    QStringList s;
    for (qint64 i : ids) s << QString::number(i);
    return s.join(QStringLiteral(", "));
}

// ------------------------------------------------------------------------------------------------- the run
// One intent being carried out: reads, the steps it runs (each through the tool the client would use), what came of
// them, and the first failure.
class Ctx {
public:
    Ctx(const IntentHost& h, QString op) : m_h(h), op(std::move(op)) {}

    QString error;          // the first failure ("" while all is well)
    QStringList commands;   // the steps run, as the client would call them
    QStringList results;    // what the op reports (gaps, positions ...)
    QStringList notes;
    QList<qint64> made, removed;  // the last step's
    QList<qint64> touched;        // objects the op moved or changed, for the answer

    bool ok() const { return error.isEmpty(); }
    bool fail(const QString& why)
    {
        if (error.isEmpty()) error = why;
        return false;
    }

    // ---- reading
    QJsonObject ask(QJsonObject req) { return m_h.ask(req); }
    QHash<qint64, QJsonObject> scene()
    {
        QHash<qint64, QJsonObject> rows;
        for (const auto& v : ask({{"cmd", "scene"}}).value(QStringLiteral("objects")).toArray()) {
            const QJsonObject o = v.toObject();
            rows.insert(qint64(o.value(QStringLiteral("id")).toDouble()), o);
        }
        return rows;
    }
    std::optional<Box> box(qint64 id)
    {
        // The scene's row: its box on the world axes (the same as get_scene's min and max).
        if (auto bx = boxOf(scene().value(id))) return bx;
        fail(QStringLiteral("object %1 is not in the model (get_scene lists the ids)").arg(id));
        return std::nullopt;
    }
    QJsonArray rowsOf(const char* what, qint64 id)
    {
        QJsonArray all;
        int from = 0;
        for (int page = 0; page < 40; ++page) {
            const QJsonObject r = ask({{"cmd", what}, {"id", id}, {"from", from}});
            if (!r.value(QStringLiteral("ok")).toBool()) {
                fail(QStringLiteral("object %1: %2").arg(id).arg(r.value(QStringLiteral("error")).toString(QStringLiteral("not readable"))));
                return {};
            }
            for (const auto& v : r.value(QLatin1String(what)).toArray()) all.append(v);
            if (!r.value(QStringLiteral("next")).isDouble()) break;
            from = r.value(QStringLiteral("next")).toInt();
        }
        return all;
    }
    std::optional<QJsonObject> rowAt(const char* what, qint64 id, int index, const char* name)
    {
        for (const auto& v : rowsOf(what, id))
            if (v.toObject().value(QStringLiteral("index")).toInt(-1) == index) return v.toObject();
        if (ok()) fail(QStringLiteral("object %1 has no %2 %3 (%4 lists them)").arg(id).arg(QLatin1String(name)).arg(index)
                           .arg(QLatin1String(what) == u"faces" ? QStringLiteral("list_faces") : QLatin1String(what) == u"edges" ? QStringLiteral("list_edges") : QStringLiteral("list_features")));
        return std::nullopt;
    }
    QJsonArray features(qint64 id)
    {
        const QJsonObject r = ask({{"cmd", "features"}, {"id", id}});
        if (!r.value(QStringLiteral("ok")).toBool()) {
            fail(QStringLiteral("object %1: %2").arg(id).arg(r.value(QStringLiteral("error")).toString(QStringLiteral("no features"))));
            return {};
        }
        return r.value(QStringLiteral("features")).toArray();
    }
    struct Clear {
        QString state;
        double distance = 0;
        std::optional<P> a, b;  // the nearest points on the moving part and on the other
    };
    std::optional<Clear> clearance(qint64 a, qint64 b)
    {
        const QJsonObject r = ask({{"cmd", "check"}, {"ids", QJsonArray{a}}, {"against", QJsonArray{b}}, {"checks", QJsonArray{"clearance"}}});
        for (const auto& v : r.value(QStringLiteral("results")).toArray()) {
            const QJsonObject o = v.toObject();
            if (o.value(QStringLiteral("check")).toString() != u"clearance") continue;
            Clear c;
            c.state = o.value(QStringLiteral("state")).toString();
            c.distance = o.value(QStringLiteral("distance")).toDouble();
            c.a = pointOf(o.value(QStringLiteral("point_a")));
            c.b = pointOf(o.value(QStringLiteral("point_b")));
            if (!o.value(QStringLiteral("distance")).isDouble() && c.state != u"intersect") break;
            return c;
        }
        fail(QStringLiteral("the clearance between %1 and %2 could not be measured (%3)").arg(a).arg(b)
                 .arg(r.value(QStringLiteral("error")).toString(QStringLiteral("check gave no distance"))));
        return std::nullopt;
    }

    // ---- steps
    bool select(const QList<qint64>& ids)
    {
        QJsonArray a;
        for (qint64 i : ids) a.append(i);
        return step(QStringLiteral("select"), {{"ids", a}, {"mode", "set"}}, QStringLiteral("select ids=%1").arg(compact(a)), false);
    }
    // A command line. With `waits`, the command may still be waiting afterwards (inputs follow).
    bool run(const QString& line, bool waits = false)
    {
        return step(QStringLiteral("run_command"), {{"command", line}}, QStringLiteral("run_command \"%1\"").arg(line), waits);
    }
    bool give(const QJsonObject& input, bool waits = true)
    {
        QStringList shown;
        for (auto it = input.begin(); it != input.end(); ++it) shown << it.key() + QLatin1Char('=') + compact(it.value());
        return step(QStringLiteral("send_input"), input, QStringLiteral("send_input ") + shown.join(QLatin1Char(' ')), waits);
    }
    bool text(const QString& t, bool waits = true) { return give({{"text", t}}, waits); }
    // Enter while the command still waits (to end a list of targets); nothing when it is done.
    bool finish()
    {
        if (!ok()) return false;
        if (!waiting) return true;
        return give({{"key", "Enter"}}, false);
    }
    // An object's id after the last step: the same, or the one solid that replaced it.
    qint64 follow(qint64 id) const
    {
        if (!removed.contains(id)) return id;
        return made.size() == 1 ? made.front() : -1;
    }

    bool waiting = false;  // a command is still waiting after the last step
    QString waitingFor;

private:
    bool step(const QString& tool, const QJsonObject& args, const QString& shown, bool waits)
    {
        if (!ok()) return false;
        commands << shown;
        const QJsonObject r = m_h.call(tool, args);
        const QString t = textOf(r);
        made.clear(), removed.clear();
        static const QRegularExpression newRe(QStringLiteral("^new: id (\\d+)")), goneRe(QStringLiteral("^removed: id (\\d+)")),
            changedRe(QStringLiteral("^changed: id (\\d+)"));
        waiting = false;
        for (const QString& line : t.split(QLatin1Char('\n'))) {
            if (auto m = newRe.match(line); m.hasMatch()) made << m.captured(1).toLongLong();
            if (auto m = goneRe.match(line); m.hasMatch()) removed << m.captured(1).toLongLong();
            if (auto m = changedRe.match(line); m.hasMatch() && !touched.contains(m.captured(1).toLongLong())) touched << m.captured(1).toLongLong();
            if (line.startsWith(QStringLiteral("running: ")) && line != u"running: (none)") waiting = true, waitingFor = line.mid(9);
            if (line.startsWith(QStringLiteral("prompt: ")) && waiting) waitingFor += QStringLiteral(" (") + line.mid(8) + QLatin1Char(')');
        }
        for (qint64 i : made)
            if (!touched.contains(i)) touched << i;
        if (r.value(QStringLiteral("isError")).toBool() || t.startsWith(QStringLiteral("error:"))) {
            QString why = t.section(QLatin1Char('\n'), 0, 0);
            if (why.startsWith(QStringLiteral("error:"))) why = why.mid(6).trimmed();
            return fail(QStringLiteral("%1: %2").arg(shown, why));
        }
        if (waiting && !waits) return fail(QStringLiteral("%1: %2 was left waiting").arg(shown, waitingFor));
        return true;
    }

    const IntentHost& m_h;

public:
    QString op;
};

// ------------------------------------------------------------------------------------------------- arguments
// Object references: an id, or a name (exactly one object of that name).
std::optional<qint64> resolveOne(Ctx& c, const QJsonValue& v, const QString& what)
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
        const QJsonObject r = c.ask({{"cmd", "find_objects"}, {"name", v.toString()}, {"exact", true}});
        const QJsonArray rows = r.value(QStringLiteral("objects")).toArray();
        if (rows.size() == 1) return qint64(rows.at(0).toObject().value(QStringLiteral("id")).toDouble());
        c.fail(rows.isEmpty() ? QStringLiteral("%1: no object is named \"%2\" (find_objects finds names)").arg(what, v.toString())
                              : QStringLiteral("%1: %2 objects are named \"%3\"; give the id").arg(what).arg(rows.size()).arg(v.toString()));
        return std::nullopt;
    }
    c.fail(QStringLiteral("%1: give an object's id (get_scene) or its name").arg(what));
    return std::nullopt;
}

QList<qint64> resolveIds(Ctx& c, const QJsonObject& a)
{
    QList<qint64> out;
    QJsonArray list;
    if (a.contains(QStringLiteral("id"))) list.append(a.value(QStringLiteral("id")));
    const QJsonValue ids = a.value(QStringLiteral("ids"));
    if (ids.isArray())
        for (const auto& v : ids.toArray()) list.append(v);
    else if (!ids.isUndefined())
        list.append(ids);
    for (const auto& v : list) {
        auto id = resolveOne(c, v, QStringLiteral("ids"));
        if (!id) return {};
        if (!out.contains(*id)) out << *id;
    }
    if (out.isEmpty()) c.fail(QStringLiteral("give the objects: id=3, or ids=[3, 4] (ids or names)"));
    return out;
}

// A face given as {"id": 4, "face": 2} (onto=, across=).
struct FaceRef {
    qint64 id = -1;
    QJsonObject row;
    P point, centre;
    V normal;
    bool plane = false;
    Box box;
};
std::optional<FaceRef> faceRef(Ctx& c, const QJsonValue& v, const QString& arg)
{
    const QJsonObject o = v.toObject();
    if (!o.value(QStringLiteral("face")).isDouble()) {
        c.fail(QStringLiteral("%1 is {\"id\": ID, \"face\": N} (list_faces gives the face numbers)").arg(arg));
        return std::nullopt;
    }
    auto id = resolveOne(c, o.value(QStringLiteral("id")), arg);
    if (!id) return std::nullopt;
    auto row = c.rowAt("faces", *id, o.value(QStringLiteral("face")).toInt(), "face");
    if (!row) return std::nullopt;
    FaceRef f;
    f.id = *id;
    f.row = *row;
    f.plane = row->value(QStringLiteral("type")).toString() == u"plane";
    auto p = pointOf(row->value(QStringLiteral("point")));
    auto n = pointOf(row->value(QStringLiteral("normal")));
    auto b = boxOf(row->value(QStringLiteral("box")).toObject());
    if (!p || !n || !b) {
        c.fail(QStringLiteral("%1: face %2 of %3 has no point and normal").arg(arg).arg(o.value(QStringLiteral("face")).toInt()).arg(*id));
        return std::nullopt;
    }
    f.point = *p;
    f.normal = V(n->x, n->y, n->z);
    f.normal.Unitize();
    f.box = *b;
    // The face's centre: its box's centre, put on its plane (a face with holes or a boss on it has its middle point
    // elsewhere).
    f.centre = f.box.centre();
    if (f.plane) f.centre = f.centre - ((f.centre - f.point) * f.normal) * f.normal;
    return f;
}

// A feature given as {"id": 3, "feature": 2}.
struct FeatureRef {
    qint64 id = -1;
    int index = -1;
    QJsonObject row;
    QString type;
};
std::optional<FeatureRef> featureRef(Ctx& c, const QJsonValue& v)
{
    const QJsonObject o = v.toObject();
    if (!o.value(QStringLiteral("feature")).isDouble()) {
        c.fail(QStringLiteral("feature is {\"id\": ID, \"feature\": N} (list_features gives the numbers)"));
        return std::nullopt;
    }
    auto id = resolveOne(c, o.value(QStringLiteral("id")), QStringLiteral("feature"));
    if (!id) return std::nullopt;
    const int n = o.value(QStringLiteral("feature")).toInt();
    for (const auto& f : c.features(*id))
        if (f.toObject().value(QStringLiteral("index")).toInt(-1) == n)
            return FeatureRef{*id, n, f.toObject(), f.toObject().value(QStringLiteral("type")).toString()};
    if (c.ok()) c.fail(QStringLiteral("solid %1 has no feature %2 (list_features lists them)").arg(*id).arg(n));
    return std::nullopt;
}

// The hole of a solid whose start is nearest `start` (features are numbered again after every edit).
std::optional<FeatureRef> holeAt(Ctx& c, qint64 solid, const P& start)
{
    std::optional<FeatureRef> best;
    double bestD = 1e300;
    for (const auto& v : c.features(solid)) {
        const QJsonObject f = v.toObject();
        if (f.value(QStringLiteral("type")).toString() != u"hole") continue;
        auto s = pointOf(f.value(QStringLiteral("start")));
        if (!s) continue;
        const double d = s->DistanceTo(start);
        if (d < bestD) bestD = d, best = FeatureRef{solid, f.value(QStringLiteral("index")).toInt(), f, QStringLiteral("hole")};
    }
    if (!best || bestD > 0.01) {
        if (c.ok()) c.fail(QStringLiteral("the hole at %1 of solid %2 was not found again after the last step").arg(pt(start)).arg(solid));
        return std::nullopt;
    }
    return best;
}

// One Move of objects by a vector.
bool moveBy(Ctx& c, const QList<qint64>& ids, const V& d)
{
    if (d.Length() <= 1e-9) return true;
    return c.select(ids) && c.run(QStringLiteral("Move 0,0,0 %1").arg(vec(d)));
}

// Several objects each by its own vector: those moving the same way go together.
bool moveEach(Ctx& c, const QList<qint64>& ids, const std::vector<V>& by)
{
    std::vector<bool> done(size_t(ids.size()), false);
    for (int i = 0; i < ids.size(); ++i) {
        if (done[size_t(i)]) continue;
        QList<qint64> group{ids[i]};
        done[size_t(i)] = true;
        for (int j = i + 1; j < ids.size(); ++j)
            if (!done[size_t(j)] && (by[size_t(j)] - by[size_t(i)]).Length() <= 1e-9) group << ids[j], done[size_t(j)] = true;
        if (!moveBy(c, group, by[size_t(i)])) return false;
    }
    return true;
}

bool rotateAbout(Ctx& c, qint64 id, const P& centre, const V& axis, double degrees)
{
    if (std::abs(degrees) <= 1e-9) return true;
    return c.select({id}) && c.run(QStringLiteral("Rotate3D %1 %2 %3").arg(pt(centre), pt(centre + axis), num(degrees)));
}

int axisIndex(const QJsonValue& v, int fallback)
{
    const QString s = v.toString().toLower();
    if (s == u"x") return 0;
    if (s == u"y") return 1;
    if (s == u"z") return 2;
    return fallback;
}

// ------------------------------------------------------------------------------------------------- the ops
bool opDrop(Ctx& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return false;
    std::optional<FaceRef> onto;
    if (a.contains(QStringLiteral("onto"))) {
        onto = faceRef(c, a.value(QStringLiteral("onto")), QStringLiteral("onto"));
        if (!onto) return false;
        if (ids.contains(onto->id)) return c.fail(QStringLiteral("onto is a face of object %1, which is one of those dropped").arg(onto->id));
        if (onto->normal.z < 0.05) return c.fail(QStringLiteral("onto: face %1 of %2 does not face up (normal %3): drop moves straight down onto it")
                                                     .arg(onto->row.value(QStringLiteral("index")).toInt()).arg(onto->id).arg(vec(onto->normal)));
    }
    const double z = a.value(QStringLiteral("z")).toDouble(0.0);
    std::vector<V> by;
    for (qint64 id : ids) {
        auto b = c.box(id);
        if (!b) return false;
        double target = z;
        if (onto) {
            const P mid = b->centre();
            if (onto->plane) {
                const V& n = onto->normal;
                target = onto->point.z - (n.x * (mid.x - onto->point.x) + n.y * (mid.y - onto->point.y)) / n.z;
            } else {
                target = onto->box.max.z;
                c.notes << QStringLiteral("face %1 of %2 is not flat: object %3 dropped to its highest point, z %4")
                               .arg(onto->row.value(QStringLiteral("index")).toInt()).arg(onto->id).arg(id).arg(num(target));
            }
            if (mid.x < onto->box.min.x - kTol || mid.x > onto->box.max.x + kTol || mid.y < onto->box.min.y - kTol || mid.y > onto->box.max.y + kTol)
                c.notes << QStringLiteral("object %1's centre is not over face %2 of %3 (it is dropped to that face's plane all the same)")
                               .arg(id).arg(onto->row.value(QStringLiteral("index")).toInt()).arg(onto->id);
        }
        const double dz = target - b->min.z;
        by.push_back(V(0, 0, std::abs(dz) < 1e-9 ? 0 : dz));
        c.results << (std::abs(dz) < 1e-9 ? QStringLiteral("id %1: its bottom is already at z %2").arg(id).arg(num(target))
                                           : QStringLiteral("id %1: bottom z %2 -> %3 (moved %4, x and y as they were)").arg(id).arg(num(b->min.z), num(target), num(dz)));
    }
    return moveEach(c, ids, by);
}

bool opPlace(Ctx& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return false;
    if (ids.size() != 1) return c.fail(QStringLiteral("place moves one object: give id"));
    const qint64 id = ids.front();
    auto onto = faceRef(c, a.value(QStringLiteral("onto")), QStringLiteral("onto"));
    if (!onto) return false;
    if (onto->id == id) return c.fail(QStringLiteral("onto is a face of the object being placed"));
    if (!onto->plane) return c.fail(QStringLiteral("onto: face %1 of %2 is not flat (place puts a part on a flat face)").arg(onto->row.value(QStringLiteral("index")).toInt()).arg(onto->id));
    const bool centre = a.value(QStringLiteral("center")).toBool(true);
    const V n = onto->normal;
    auto b = c.box(id);
    if (!b) return false;
    // 1. Its bottom (the side facing down, -Z) turned to face the face: its +Z along the face's normal.
    V axis;
    double deg = 0;
    if (I::rotationBetween(V::ZAxis, n, axis, deg, V::YAxis) && deg > 1e-9) {
        if (!rotateAbout(c, id, b->centre(), axis, deg)) return false;
        c.results << QStringLiteral("turned %1 degrees about %2 so its bottom faces the face").arg(num(deg), vec(axis));
    }
    // 2. An edge of it lined up with an edge of the other (align_edge={"edge": i, "to": j}): turned about the normal
    // so the edge's side of it faces the other edge's side of the face.
    std::optional<QJsonObject> alignTo;
    int alignEdge = -1;
    if (a.contains(QStringLiteral("align_edge"))) {
        const QJsonObject ae = a.value(QStringLiteral("align_edge")).toObject();
        if (!ae.value(QStringLiteral("edge")).isDouble() || !ae.value(QStringLiteral("to")).isDouble())
            return c.fail(QStringLiteral("align_edge is {\"edge\": i, \"to\": j}: edge i of the placed object (list_edges) along edge j of onto's object"));
        alignEdge = ae.value(QStringLiteral("edge")).toInt();
        alignTo = c.rowAt("edges", onto->id, ae.value(QStringLiteral("to")).toInt(), "edge");
        if (!alignTo) return false;
        auto mine = c.rowAt("edges", id, alignEdge, "edge");
        if (!mine) return false;
        auto ms = pointOf(mine->value(QStringLiteral("start"))), me = pointOf(mine->value(QStringLiteral("end")));
        auto ts = pointOf(alignTo->value(QStringLiteral("start"))), te = pointOf(alignTo->value(QStringLiteral("end")));
        if (!ms || !me || !ts || !te) return c.fail(QStringLiteral("align_edge: the edges have no ends"));
        auto nb = c.box(id);
        if (!nb) return false;
        const P mineMid = 0.5 * (*ms + *me), toMid = 0.5 * (*ts + *te);
        V dm = *me - *ms, dt = *te - *ts;
        auto across = [&](V v, const V& along) {
            v = v - (v * n) * n;
            V u = along - (along * n) * n;
            if (u.Unitize()) v = v - (v * u) * u;
            return v;
        };
        const V sm = across(mineMid - nb->centre(), dm), st = across(toMid - onto->centre, dt);
        double turn = sm.Length() > kTol && st.Length() > kTol ? I::signedAngle(sm, st, n) : I::lineAngle(dm, dt, n);
        if (!rotateAbout(c, id, nb->centre(), n, turn)) return false;
        if (std::abs(turn) > 1e-9) c.results << QStringLiteral("turned %1 degrees about the face's normal so edge %2 lies along edge %3 of %4")
                                                    .arg(num(turn)).arg(alignEdge).arg(ae.value(QStringLiteral("to")).toInt()).arg(onto->id);
    }
    // 3. rotate= more degrees about the normal.
    if (a.value(QStringLiteral("rotate")).isDouble()) {
        auto nb = c.box(id);
        if (!nb) return false;
        if (!rotateAbout(c, id, nb->centre(), n, a.value(QStringLiteral("rotate")).toDouble())) return false;
    }
    // 4. Moved: its bottom onto the face's plane, its centre over the face's centre (center=true).
    auto nb = c.box(id);
    if (!nb) return false;
    const int k = I::worldAxisOf(n);
    V move(0, 0, 0);
    if (k >= 0) {
        const double bottom = n[k] > 0 ? nb->min[k] : nb->max[k];
        move[k] = onto->point[k] - bottom;
        if (centre)
            for (int j = 0; j < 3; ++j)
                if (j != k) move[j] = onto->centre[j] - nb->centre()[j];
    } else {
        // A slanted face: the centre well off the face along its normal, then down by the measured gap.
        const P from = nb->centre();
        P target = centre ? onto->centre : from - ((from - onto->point) * n) * n;
        target = target + (nb->diagonal() + 1.0) * n;
        if (!moveBy(c, {id}, target - from)) return false;
        auto cl = c.clearance(id, onto->id);
        if (!cl) return false;
        move = -cl->distance * n;
    }
    if (!moveBy(c, {id}, move)) return false;
    // 5. The edge flush with the other edge (across it, in the face's plane).
    if (alignTo) {
        auto mine = c.rowAt("edges", id, alignEdge, "edge");
        if (!mine) return false;
        const P ms = *pointOf(mine->value(QStringLiteral("start"))), me = *pointOf(mine->value(QStringLiteral("end")));
        const P ts = *pointOf(alignTo->value(QStringLiteral("start"))), te = *pointOf(alignTo->value(QStringLiteral("end")));
        V u = te - ts;
        u = u - (u * n) * n;
        u.Unitize();
        V w = (0.5 * (ts + te)) - (0.5 * (ms + me));
        w = w - (w * n) * n - (w * u) * u;
        if (!moveBy(c, {id}, w)) return false;
    }
    auto cl = c.clearance(id, onto->id);
    if (!cl) return false;
    auto fb = c.box(id);
    if (!fb) return false;
    c.results << QStringLiteral("on face %1 of %2: now %3 (check clearance: %4, %5 apart); its box %6 to %7")
                     .arg(onto->row.value(QStringLiteral("index")).toInt()).arg(onto->id)
                     .arg(cl->state == u"touch" || cl->distance <= kTol ? QStringLiteral("touching") : QStringLiteral("not touching"), cl->state, num(cl->distance), pt(fb->min), pt(fb->max));
    if (centre) c.results << QStringLiteral("its centre is over the face's centre %1").arg(pt(onto->centre));
    return true;
}

bool opGap(Ctx& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return false;
    if (ids.size() != 1) return c.fail(QStringLiteral("gap moves one part: give id (and to= the other)"));
    const qint64 id = ids.front();
    auto other = resolveOne(c, a.value(QStringLiteral("to")), QStringLiteral("to"));
    if (!other) return false;
    if (*other == id) return c.fail(QStringLiteral("to is the part being moved"));
    if (!a.value(QStringLiteral("distance")).isDouble() || a.value(QStringLiteral("distance")).toDouble() < 0)
        return c.fail(QStringLiteral("give distance=, the gap wanted (0 or more)"));
    const double want = a.value(QStringLiteral("distance")).toDouble();
    std::optional<V> given;
    if (a.contains(QStringLiteral("direction"))) {
        given = directionOf(a.value(QStringLiteral("direction")));
        if (!given) return c.fail(QStringLiteral("direction is \"x\", \"-y\", \"z\" ... or [x, y, z]"));
    }
    auto bm = c.box(id), bo = c.box(*other);
    if (!bm || !bo) return false;
    const V centres = bm->centre() - bo->centre();
    // The box gap along an axis direction (negative: overlapping), the moving part on the side `u` points to.
    auto boxGap = [&](const Box& m, const V& u) {
        const int k = I::worldAxisOf(u);
        if (k < 0) return std::optional<double>{};
        return std::optional<double>(u[k] > 0 ? m.min[k] - bo->max[k] : bo->min[k] - m.max[k]);
    };
    auto cl = c.clearance(id, *other);
    if (!cl) return false;
    V u;
    double t = 0;
    const bool clear = cl->state == u"clear" && cl->a && cl->b && cl->distance > kTol;
    if (given) {
        u = *given;
        if (u * centres < 0) u = -u;  // the part stays on its side
    } else if (clear) {
        u = *cl->a - *cl->b;
        u.Unitize();
    } else {
        // Touching or overlapping: out along the world axis its centre is farthest from the other's.
        int k = 0;
        for (int j = 1; j < 3; ++j)
            if (std::abs(centres[j]) > std::abs(centres[k])) k = j;
        u = V(0, 0, 0);
        u[k] = centres[k] < 0 ? -1 : 1;
    }
    if (clear) {
        const double along = given ? ([&] { V v = *cl->a - *cl->b; v.Unitize(); return v * u; })() : 1.0;
        t = std::abs(along) > 0.2 ? (want - cl->distance) / along : want - cl->distance;
    } else if (auto g = boxGap(*bm, u)) {
        t = want - *g;
    } else {
        t = want + (bm->diagonal() + bo->diagonal()) * 0.5;
    }
    // Moved, measured again; a few more steps when the faces are not flat against each other (secant).
    double moved = 0, lastT = 0, lastD = clear ? cl->distance : -1;
    double d = -1;
    for (int round = 0; round < 6; ++round) {
        if (!moveBy(c, {id}, t * u)) return false;
        moved += t;
        cl = c.clearance(id, *other);
        if (!cl) return false;
        d = cl->state == u"clear" ? cl->distance : 0.0;
        if (std::abs(d - want) <= kTol && cl->state != u"intersect") break;
        double next = want - d;
        if (cl->state != u"clear") {
            next = std::max(std::abs(t), 1.0);  // still touching or overlapping: further out
        } else if (lastD >= 0 && std::abs(d - lastD) > 1e-9) {
            next = (want - d) * (moved - lastT) / (d - lastD);
        }
        lastT = moved, lastD = cl->state == u"clear" ? d : -1;
        t = next;
    }
    if (std::abs(d - want) > kTol || cl->state == u"intersect")
        return c.fail(QStringLiteral("the gap could not be made %1 by moving along %2 (it is %3 now): give another direction").arg(num(want), vec(u), num(d)));
    c.results << QStringLiteral("gap between %1 and %2: %3 (check clearance: %4, nearest points %5 and %6); %1 moved %7 along %8")
                     .arg(id).arg(*other).arg(num(d), cl->state, cl->a ? pt(*cl->a) : QStringLiteral("-"), cl->b ? pt(*cl->b) : QStringLiteral("-"), num(moved), vec(u));
    return true;
}

struct SideSpec {
    std::vector<int> axes;
    I::Side side;
};
std::optional<SideSpec> sideOf(const QString& s)
{
    static const std::map<QString, SideSpec> m = {
        {QStringLiteral("left"), {{0}, I::Side::Min}},      {QStringLiteral("right"), {{0}, I::Side::Max}},
        {QStringLiteral("front"), {{1}, I::Side::Min}},     {QStringLiteral("back"), {{1}, I::Side::Max}},
        {QStringLiteral("bottom"), {{2}, I::Side::Min}},    {QStringLiteral("top"), {{2}, I::Side::Max}},
        {QStringLiteral("center_x"), {{0}, I::Side::Centre}}, {QStringLiteral("center_y"), {{1}, I::Side::Centre}},
        {QStringLiteral("center_z"), {{2}, I::Side::Centre}}, {QStringLiteral("center"), {{0, 1}, I::Side::Centre}},
    };
    const auto it = m.find(s.toLower());
    if (it == m.end()) return std::nullopt;
    return it->second;
}

bool opAlign(Ctx& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return false;
    auto spec = sideOf(a.value(QStringLiteral("side")).toString());
    if (!spec) return c.fail(QStringLiteral("side is left, right, front, back, bottom, top, center_x, center_y, center_z or center (x and y)"));
    std::optional<Box> ref;
    std::optional<qint64> refId;
    if (a.contains(QStringLiteral("to"))) {
        refId = resolveOne(c, a.value(QStringLiteral("to")), QStringLiteral("to"));
        if (!refId) return false;
        ref = c.box(*refId);
        if (!ref) return false;
    } else if (ids.size() < 2 && !a.contains(QStringLiteral("value"))) {
        return c.fail(QStringLiteral("align lines up two or more objects, or one with to= (another object) or value= (a coordinate)"));
    }
    std::vector<Box> boxes;
    for (qint64 id : ids) {
        auto b = c.box(id);
        if (!b) return false;
        boxes.push_back(*b);
    }
    std::vector<V> by(boxes.size(), V(0, 0, 0));
    for (int k : spec->axes) {
        std::vector<I::Span> spans;
        for (const Box& b : boxes) spans.push_back(b.span(k));
        std::optional<double> to;
        if (ref) to = spec->side == I::Side::Min ? ref->min[k] : spec->side == I::Side::Max ? ref->max[k] : ref->centre()[k];
        else if (a.value(QStringLiteral("value")).isDouble()) to = a.value(QStringLiteral("value")).toDouble();
        const std::vector<double> s = I::alignShifts(spans, spec->side, to);
        for (size_t i = 0; i < s.size(); ++i) by[i][k] = s[i];
    }
    for (int i = 0; i < ids.size(); ++i)
        c.results << QStringLiteral("id %1: moved %2").arg(ids[i]).arg(vec(by[size_t(i)]));
    if (refId) c.results << QStringLiteral("lined up with object %1's %2").arg(*refId).arg(a.value(QStringLiteral("side")).toString());
    return moveEach(c, ids, by);
}

bool opDistribute(Ctx& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return false;
    std::vector<Box> boxes;
    for (qint64 id : ids) {
        auto b = c.box(id);
        if (!b) return false;
        boxes.push_back(*b);
    }
    // Along the axis given, or the one the centres are spread most along.
    int k = 0;
    {
        double best = -1;
        for (int j = 0; j < 3; ++j) {
            double lo = 1e300, hi = -1e300;
            for (const Box& b : boxes) lo = std::min(lo, b.centre()[j]), hi = std::max(hi, b.centre()[j]);
            if (hi - lo > best + 1e-9) best = hi - lo, k = j;
        }
    }
    if (a.contains(QStringLiteral("axis"))) {
        k = axisIndex(a.value(QStringLiteral("axis")), -1);
        if (k < 0) return c.fail(QStringLiteral("axis is x, y or z"));
    }
    I::Spread how = I::Spread::Even;
    double value = 0;
    if (a.contains(QStringLiteral("spacing")) && a.contains(QStringLiteral("step"))) return c.fail(QStringLiteral("give spacing (the gap between neighbours) or step (centre to centre), not both"));
    if (a.value(QStringLiteral("spacing")).isDouble()) how = I::Spread::Gap, value = a.value(QStringLiteral("spacing")).toDouble();
    if (a.value(QStringLiteral("step")).isDouble()) how = I::Spread::Step, value = a.value(QStringLiteral("step")).toDouble();
    std::vector<I::Span> spans;
    for (const Box& b : boxes) spans.push_back(b.span(k));
    std::string why;
    const std::vector<double> s = I::distributeShifts(spans, how, value, &why);
    if (s.empty()) return c.fail(QString::fromStdString(why));
    std::vector<V> by;
    const char* axisName[] = {"x", "y", "z"};
    for (size_t i = 0; i < s.size(); ++i) {
        V v(0, 0, 0);
        v[k] = s[i];
        by.push_back(v);
    }
    const std::vector<int> order = I::orderByCentre(spans);
    QStringList row;
    for (int i : order) row << QStringLiteral("%1 (%2 %3..%4)").arg(ids[i]).arg(QLatin1String(axisName[k])).arg(num(spans[size_t(i)].min + s[size_t(i)]), num(spans[size_t(i)].max + s[size_t(i)]));
    c.results << QStringLiteral("along %1, in order: %2").arg(QLatin1String(axisName[k]), row.join(QStringLiteral(", ")));
    return moveEach(c, ids, by);
}

// ---- features: holes and bosses copied to other places
struct Placement {  // where a copy of a feature goes: a move, a turn about an axis, or a mirror
    enum Kind { Move, Turn, Mirror } kind = Move;
    V by;
    P centre;
    V axis;
    double degrees = 0;
    P origin;
    V normal;
    P apply(const P& p) const
    {
        if (kind == Move) return p + by;
        if (kind == Turn) return I::rotated(p, centre, axis, degrees);
        return I::mirrorPoint(p, origin, normal);
    }
    V applyDir(const V& v) const
    {
        if (kind == Move) return v;
        if (kind == Turn) {
            const P q = I::rotated(P(v.x, v.y, v.z), P::Origin, axis, degrees);
            return V(q.x, q.y, q.z);
        }
        return I::mirrorVector(v, normal);
    }
};

// The flat face of `solid` with normal `up` whose plane holds `at` and whose box holds it: where a boss copy stands.
std::optional<int> baseFaceAt(Ctx& c, qint64 solid, const P& at, const V& up)
{
    for (const auto& v : c.rowsOf("faces", solid)) {
        const QJsonObject f = v.toObject();
        if (f.value(QStringLiteral("type")).toString() != u"plane") continue;
        auto p = pointOf(f.value(QStringLiteral("point"))), nn = pointOf(f.value(QStringLiteral("normal")));
        auto b = boxOf(f.value(QStringLiteral("box")).toObject());
        if (!p || !nn || !b) continue;
        V n(nn->x, nn->y, nn->z);
        if (n * up < 0.999 || std::abs((at - *p) * n) > kTol) continue;
        bool inside = true;
        for (int k = 0; k < 3; ++k) inside = inside && at[k] >= b->min[k] - kTol && at[k] <= b->max[k] + kTol;
        if (inside) return f.value(QStringLiteral("index")).toInt();
    }
    return std::nullopt;
}

// A boss copied to each placement: its top's outline (DupFaceBorder), copies of that curve, then Boss from each copy
// down to the face under it (Mode=ToBoundary); the curves are deleted after.
bool bossCopies(Ctx& c, qint64& solid, const FeatureRef& boss, const std::vector<Placement>& places)
{
    const QJsonObject& f = boss.row;
    if (!f.value(QStringLiteral("top_face")).isDouble()) return c.fail(QStringLiteral("boss %1 has no flat top to copy").arg(boss.index));
    auto base = pointOf(f.value(QStringLiteral("centre")));
    auto upP = pointOf(f.value(QStringLiteral("up")));
    if (!base || !upP) return c.fail(QStringLiteral("boss %1 has no centre and direction").arg(boss.index));
    const V up(upP->x, upP->y, upP->z);
    if (!c.run(QStringLiteral("DupFaceBorder"), true) || !c.give({{"part", QJsonObject{{"id", solid}, {"face", f.value(QStringLiteral("top_face"))}}}}) ||
        !c.finish())
        return false;
    QList<qint64> curves = c.made;
    if (curves.isEmpty()) return c.fail(QStringLiteral("DupFaceBorder made no curve of boss %1's top").arg(boss.index));
    // The outline: the curve with the largest box (a boss with a hole in its top has an inner one too).
    qint64 outline = curves.front();
    double biggest = -1;
    for (qint64 cv : curves) {
        auto b = c.box(cv);
        if (b && b->diagonal() > biggest) biggest = b->diagonal(), outline = cv;
    }
    QList<qint64> extra = curves;
    extra.removeAll(outline);
    if (!extra.isEmpty() && !(c.select(extra) && c.run(QStringLiteral("Delete")))) return false;
    // The copies of the outline, one for each placement.
    QList<qint64> copies;
    for (const Placement& pl : places) {
        if (!c.select({outline})) return false;
        QString line;
        if (pl.kind == Placement::Move) {
            line = QStringLiteral("Copy 0,0,0 %1").arg(vec(pl.by));
        } else if (pl.kind == Placement::Turn) {
            line = QStringLiteral("Rotate3D Copy=Yes %1 %2 %3").arg(pt(pl.centre), pt(pl.centre + pl.axis), num(pl.degrees));
        } else {
            const auto p3 = I::planePoints(pl.origin, pl.normal, 10.0);
            line = QStringLiteral("Mirror Copy=Yes 3Point %1 %2 %3").arg(pt(p3[0]), pt(p3[1]), pt(p3[2]));
        }
        if (!c.run(line, true)) return false;
        QList<qint64> got = c.made;  // made by the line; Enter (when it still waits) makes nothing more
        if (!c.finish()) return false;
        got += c.made;
        if (got.isEmpty()) return c.fail(QStringLiteral("the copy of boss %1's outline was not made").arg(boss.index));
        copies << got.front();
    }
    // A boss from each copy, down to the face under it.
    for (size_t i = 0; i < places.size(); ++i) {
        const P at = places[i].apply(*base);
        const V upThere = places[i].applyDir(up);
        auto face = baseFaceAt(c, solid, at, upThere);
        if (!face) return c.fail(QStringLiteral("there is no flat face of solid %1 at %2 for the copy of boss %3 to stand on").arg(solid).arg(pt(at)).arg(boss.index));
        if (!c.run(QStringLiteral("Boss Mode=ToBoundary Draft=0"), true) || !c.give({{"object", QJsonObject{{"id", copies[int(i)]}}}}) ||
            !c.give({{"part", QJsonObject{{"id", solid}, {"face", *face}}}}) || !c.finish())
            return false;
        const qint64 next = c.follow(solid);
        if (next < 0) return c.fail(QStringLiteral("after Boss, solid %1 was not found again").arg(solid));
        solid = next;
        c.results << QStringLiteral("boss copy at %1 (standing on face %2)").arg(pt(at)).arg(*face);
    }
    // The curves go.
    QList<qint64> left;
    const auto rows = c.scene();
    for (qint64 cv : copies + QList<qint64>{outline})
        if (rows.contains(cv)) left << cv;
    if (!left.isEmpty() && !(c.select(left) && c.run(QStringLiteral("Delete")))) return false;
    return true;
}

// The hole of `solid` starting at `from` moved (MoveHole) or copied (CopyHole) so it starts at `to`.
bool moveHole(Ctx& c, qint64& solid, const P& from, const P& to, bool copy)
{
    auto h = holeAt(c, solid, from);
    if (!h) return false;
    if (!c.run(copy ? QStringLiteral("CopyHole") : QStringLiteral("MoveHole"), true) ||
        !c.give({{"feature", QJsonObject{{"id", solid}, {"feature", h->index}}}}) || !c.give({{"key", "Enter"}}) || !c.text(pt(from)) ||
        !c.text(pt(to), false))
        return false;
    const qint64 next = c.follow(solid);
    if (next < 0) return c.fail(QStringLiteral("after %1, solid %2 was not found again").arg(copy ? QStringLiteral("CopyHole") : QStringLiteral("MoveHole")).arg(solid));
    solid = next;
    return true;
}

// A hole copied to each place (CopyHole from its start to the place), found again by its start after each step.
bool holeCopies(Ctx& c, qint64& solid, const FeatureRef& hole, const std::vector<P>& targets)
{
    const P start = *pointOf(hole.row.value(QStringLiteral("start")));
    for (const P& to : targets) {
        if (!moveHole(c, solid, start, to, true)) return false;
        c.results << QStringLiteral("hole copy at %1").arg(pt(to));
    }
    return true;
}

// pattern: copies of objects, or of a hole or a boss, along a line (linear={count, spacing, direction}) or round an
// axis (polar={count, angle, centre or about, axis}). count includes the original.
bool opPattern(Ctx& c, const QJsonObject& a)
{
    const bool linear = a.contains(QStringLiteral("linear")), polar = a.contains(QStringLiteral("polar"));
    if (linear == polar) return c.fail(QStringLiteral("give linear={count, spacing, direction} or polar={count, angle, centre or about, axis}"));
    const QJsonObject spec = a.value(linear ? QStringLiteral("linear") : QStringLiteral("polar")).toObject();
    const int count = spec.value(QStringLiteral("count")).toInt(0);
    if (count < 2) return c.fail(QStringLiteral("count is how many in all, the original included (2 or more)"));
    std::optional<FeatureRef> feature;
    QList<qint64> ids;
    if (a.contains(QStringLiteral("feature"))) {
        feature = featureRef(c, a.value(QStringLiteral("feature")));
        if (!feature) return false;
        if (feature->type != u"hole" && feature->type != u"boss")
            return c.fail(QStringLiteral("feature %1 is a %2: pattern copies holes and bosses").arg(feature->index).arg(feature->type));
    } else {
        ids = resolveIds(c, a);
        if (!c.ok()) return false;
    }
    std::vector<Placement> places;
    if (linear) {
        if (!spec.value(QStringLiteral("spacing")).isDouble()) return c.fail(QStringLiteral("linear needs spacing (centre to centre)"));
        auto dir = directionOf(spec.value(QStringLiteral("direction")).isUndefined() ? QJsonValue(QStringLiteral("x")) : spec.value(QStringLiteral("direction")));
        if (!dir) return c.fail(QStringLiteral("linear's direction is \"x\", \"-y\" ... or [x, y, z]"));
        const double s = spec.value(QStringLiteral("spacing")).toDouble();
        for (int k = 1; k < count; ++k) {
            Placement p;
            p.by = double(k) * s * *dir;
            places.push_back(p);
        }
    } else {
        const double total = spec.value(QStringLiteral("angle")).toDouble(360.0);
        auto ax = directionOf(spec.value(QStringLiteral("axis")).isUndefined() ? QJsonValue(QStringLiteral("z")) : spec.value(QStringLiteral("axis")));
        if (!ax) return c.fail(QStringLiteral("polar's axis is \"x\", \"y\", \"z\" or [x, y, z]"));
        std::optional<P> centre = pointOf(spec.value(QStringLiteral("centre")));
        if (!centre) centre = pointOf(spec.value(QStringLiteral("center")));
        if (!centre && spec.contains(QStringLiteral("about"))) {
            auto id = resolveOne(c, spec.value(QStringLiteral("about")), QStringLiteral("polar about"));
            if (!id) return false;
            auto b = c.box(*id);
            if (!b) return false;
            centre = b->centre();
        }
        if (!centre) return c.fail(QStringLiteral("polar needs centre=[x, y, z] or about=ID (round that object's centre)"));
        for (double deg : I::polarAngles(count, total)) {
            Placement p;
            p.kind = Placement::Turn;
            p.centre = *centre, p.axis = *ax, p.degrees = deg;
            places.push_back(p);
        }
    }
    if (feature) {
        qint64 solid = feature->id;
        if (feature->type == u"boss") return bossCopies(c, solid, *feature, places);
        const P start = *pointOf(feature->row.value(QStringLiteral("start")));
        auto axP = pointOf(feature->row.value(QStringLiteral("axis")));
        const V holeAxis = axP ? V(axP->x, axP->y, axP->z) : V::ZAxis;
        std::vector<P> targets;
        for (const Placement& p : places) {
            if (p.applyDir(holeAxis) * holeAxis < 0.9999)
                return c.fail(QStringLiteral("a copy of hole %1 would point another way (the pattern must keep the hole's axis %2: a "
                                             "polar pattern turns about an axis along it)").arg(feature->index).arg(vec(holeAxis)));
            targets.push_back(p.apply(start));
        }
        return holeCopies(c, solid, *feature, targets);
    }
    if (!c.select(ids)) return false;
    if (linear) {
        QStringList to;
        for (const Placement& p : places) to << vec(p.by);
        if (!c.run(QStringLiteral("Copy 0,0,0 %1").arg(to.join(QLatin1Char(' '))), true) || !c.finish()) return false;
    } else {
        QStringList angles;
        for (const Placement& p : places) angles << num(p.degrees);
        const Placement& p0 = places.front();
        if (!c.run(QStringLiteral("Rotate3D Copy=Yes %1 %2 %3").arg(pt(p0.centre), pt(p0.centre + p0.axis), angles.join(QLatin1Char(' '))), true) || !c.finish())
            return false;
    }
    c.results << QStringLiteral("%1 in all (%2 copies of %3 objects)").arg(count).arg(int(places.size()) * ids.size()).arg(ids.size());
    return true;
}

// The holes of a row (a pattern from list_features, or holes=[...]) and the row's direction.
bool rowHoles(Ctx& c, const QJsonObject& a, qint64 solid, std::vector<QJsonObject>& holes, V& dir)
{
    const QJsonArray all = c.features(solid);
    if (!c.ok()) return false;
    auto byIndex = [&](int i) -> std::optional<QJsonObject> {
        for (const auto& v : all)
            if (v.toObject().value(QStringLiteral("index")).toInt(-1) == i) return v.toObject();
        return std::nullopt;
    };
    QList<int> members;
    dir = V(0, 0, 0);
    if (a.value(QStringLiteral("feature")).isDouble()) {
        auto f = byIndex(a.value(QStringLiteral("feature")).toInt());
        if (!f) return c.fail(QStringLiteral("solid %1 has no feature %2 (list_features)").arg(solid).arg(a.value(QStringLiteral("feature")).toInt()));
        if (f->value(QStringLiteral("type")).toString() == u"hole") return c.fail(QStringLiteral("feature %1 is one hole: give the pattern it belongs to (its 'pattern'), or holes=[...]").arg(a.value(QStringLiteral("feature")).toInt()));
        if (f->value(QStringLiteral("type")).toString() != u"pattern") return c.fail(QStringLiteral("feature %1 is not a row of holes").arg(a.value(QStringLiteral("feature")).toInt()));
        if (f->value(QStringLiteral("arrangement")).toString() != u"linear") return c.fail(QStringLiteral("pattern %1 is %2: respace changes a straight row").arg(a.value(QStringLiteral("feature")).toInt()).arg(f->value(QStringLiteral("arrangement")).toString()));
        for (const auto& m : f->value(QStringLiteral("members")).toArray()) members << m.toInt();
        if (auto d = pointOf(f->value(QStringLiteral("direction")))) dir = V(d->x, d->y, d->z);
    } else if (a.value(QStringLiteral("holes")).isArray()) {
        for (const auto& m : a.value(QStringLiteral("holes")).toArray()) members << m.toInt(-1);
    } else {
        return c.fail(QStringLiteral("give feature= (a row of holes from list_features: type pattern) or holes=[feature numbers]"));
    }
    for (int m : members) {
        auto f = byIndex(m);
        if (!f || f->value(QStringLiteral("type")).toString() != u"hole") return c.fail(QStringLiteral("feature %1 of solid %2 is not a hole").arg(m).arg(solid));
        holes.push_back(*f);
    }
    if (holes.size() < 2) return c.fail(QStringLiteral("a row needs two holes or more"));
    if (dir.IsZero() || !dir.Unitize()) {
        // From the first hole to the one farthest from it.
        const P s0 = *pointOf(holes.front().value(QStringLiteral("start")));
        double far = 0;
        for (const auto& h : holes) {
            const P s = *pointOf(h.value(QStringLiteral("start")));
            if (s.DistanceTo(s0) > far) far = s.DistanceTo(s0), dir = s - s0;
        }
        if (!dir.Unitize()) return c.fail(QStringLiteral("the holes are all at one place"));
    }
    // On a line?
    const P s0 = *pointOf(holes.front().value(QStringLiteral("start")));
    for (const auto& h : holes) {
        V off = *pointOf(h.value(QStringLiteral("start"))) - s0;
        off = off - (off * dir) * dir;
        if (off.Length() > 0.01) return c.fail(QStringLiteral("the holes are not in one straight row (hole %1 is %2 off it)").arg(h.value(QStringLiteral("index")).toInt()).arg(num(off.Length())));
    }
    return true;
}

bool opRespace(Ctx& c, const QJsonObject& a)
{
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return false;
    if (ids.size() != 1) return c.fail(QStringLiteral("respace works on one solid: give id"));
    qint64 solid = ids.front();
    if (!a.value(QStringLiteral("spacing")).isDouble() || a.value(QStringLiteral("spacing")).toDouble() <= 0)
        return c.fail(QStringLiteral("give spacing=, the new distance between neighbouring holes (centre to centre)"));
    const double spacing = a.value(QStringLiteral("spacing")).toDouble();
    const QString keepWord = a.value(QStringLiteral("keep")).toString(QStringLiteral("first")).toLower();
    const I::Keep keep = keepWord == u"center" || keepWord == u"centre" ? I::Keep::Centre : keepWord == u"last" ? I::Keep::Last : I::Keep::First;
    if (keepWord != u"first" && keepWord != u"last" && keepWord != u"center" && keepWord != u"centre")
        return c.fail(QStringLiteral("keep is first, last or center (which stays where it is)"));
    std::vector<QJsonObject> holes;
    V dir;
    if (!rowHoles(c, a, solid, holes, dir)) return false;
    const P s0 = *pointOf(holes.front().value(QStringLiteral("start")));
    std::vector<double> pos;
    std::vector<P> starts;
    for (const auto& h : holes) {
        starts.push_back(*pointOf(h.value(QStringLiteral("start"))));
        pos.push_back((starts.back() - s0) * dir);
    }
    // The direction pointing from the smallest to the largest along the row stays as it is; positions measured on it.
    const std::vector<double> moved = I::respacePositions(pos, spacing, keep);
    const std::vector<int> order = I::respaceOrder(pos, moved);
    int count = 0;
    for (int i : order) {
        const double d = moved[size_t(i)] - pos[size_t(i)];
        if (std::abs(d) <= 1e-9) continue;
        if (!moveHole(c, solid, starts[size_t(i)], starts[size_t(i)] + d * dir, false)) return false;
        ++count;
    }
    // Measured again.
    std::vector<double> now;
    for (const auto& v : c.features(solid)) {
        const QJsonObject f = v.toObject();
        if (f.value(QStringLiteral("type")).toString() != u"hole") continue;
        const P s = *pointOf(f.value(QStringLiteral("start")));
        for (size_t i = 0; i < starts.size(); ++i)
            if (s.DistanceTo(starts[i] + (moved[i] - pos[i]) * dir) <= 0.01) now.push_back((s - s0) * dir);
    }
    std::sort(now.begin(), now.end());
    QStringList gaps;
    for (size_t i = 1; i < now.size(); ++i) gaps << num(now[i] - now[i - 1]);
    if (now.size() != holes.size()) return c.fail(QStringLiteral("after moving, %1 of the %2 holes were found where they should be").arg(now.size()).arg(holes.size()));
    c.results << QStringLiteral("%1 holes along %2, spacing now %3 (list_features measured; %4 moved, the %5 one stayed)")
                     .arg(holes.size()).arg(vec(dir), gaps.join(QStringLiteral(", "))).arg(count).arg(keepWord);
    return true;
}

// The mirror plane: plane="x"|"y"|"z" (across that axis) or {origin, normal}; through origin=, about= (an object's
// centre) or across= (a face's plane).
bool mirrorPlane(Ctx& c, const QJsonObject& a, std::optional<P> fallback, P& origin, V& normal)
{
    if (a.contains(QStringLiteral("across"))) {
        auto f = faceRef(c, a.value(QStringLiteral("across")), QStringLiteral("across"));
        if (!f) return false;
        if (!f->plane) return c.fail(QStringLiteral("across: the face is not flat"));
        origin = f->point, normal = f->normal;
        return true;
    }
    const QJsonValue pl = a.value(QStringLiteral("plane"));
    if (pl.isObject()) {
        auto o = pointOf(pl.toObject().value(QStringLiteral("origin")));
        auto n = directionOf(pl.toObject().value(QStringLiteral("normal")));
        if (!o || !n) return c.fail(QStringLiteral("plane is \"x\", \"y\", \"z\" or {\"origin\": [x,y,z], \"normal\": [x,y,z]}"));
        origin = *o, normal = *n;
        return true;
    }
    auto n = directionOf(pl);
    if (!n) return c.fail(QStringLiteral("give plane=\"x\" (the mirror plane across x, i.e. the YZ plane), \"y\", \"z\" or {origin, normal}; or across={id, face}"));
    normal = *n;
    if (auto o = pointOf(a.value(QStringLiteral("origin")))) {
        origin = *o;
    } else if (a.contains(QStringLiteral("about"))) {
        auto id = resolveOne(c, a.value(QStringLiteral("about")), QStringLiteral("about"));
        if (!id) return false;
        auto b = c.box(*id);
        if (!b) return false;
        origin = b->centre();
    } else if (fallback) {
        origin = *fallback;
    } else {
        return c.fail(QStringLiteral("say where the mirror plane is: about=ID (through that object's centre), origin=[x, y, z] or across={id, face}"));
    }
    return true;
}

bool opMirror(Ctx& c, const QJsonObject& a)
{
    if (a.contains(QStringLiteral("feature"))) {
        auto f = featureRef(c, a.value(QStringLiteral("feature")));
        if (!f) return false;
        if (f->type != u"hole" && f->type != u"boss") return c.fail(QStringLiteral("feature %1 is a %2: mirror copies holes and bosses").arg(f->index).arg(f->type));
        auto sb = c.box(f->id);
        if (!sb) return false;
        P origin;
        V normal;
        if (!mirrorPlane(c, a, sb->centre(), origin, normal)) return false;  // a feature: through the solid's centre by default
        Placement pl;
        pl.kind = Placement::Mirror;
        pl.origin = origin, pl.normal = normal;
        qint64 solid = f->id;
        if (f->type == u"boss") return bossCopies(c, solid, *f, {pl});
        const P start = *pointOf(f->row.value(QStringLiteral("start")));
        auto axP = pointOf(f->row.value(QStringLiteral("axis")));
        const V axis = axP ? V(axP->x, axP->y, axP->z) : V::ZAxis;
        if (pl.applyDir(axis) * axis < 0.9999)
            return c.fail(QStringLiteral("the mirror plane crosses hole %1's axis: its mirror image would be drilled from the other side. Mirror "
                                         "it across a plane along its axis (plane=\"x\" or \"y\" for a hole drilled down)").arg(f->index));
        const P to = pl.apply(start);
        if (to.DistanceTo(start) <= kTol) return c.fail(QStringLiteral("hole %1 lies on the mirror plane: its mirror image is itself").arg(f->index));
        if (!moveHole(c, solid, start, to, true)) return false;
        c.results << QStringLiteral("hole %1 mirrored: a copy at %2 (plane through %3, normal %4)").arg(f->index).arg(pt(to), pt(origin), vec(normal));
        return true;
    }
    const QList<qint64> ids = resolveIds(c, a);
    if (!c.ok()) return false;
    P origin;
    V normal;
    if (!mirrorPlane(c, a, std::nullopt, origin, normal)) return false;
    const bool copy = a.value(QStringLiteral("copy")).toBool(true);
    const auto p3 = I::planePoints(origin, normal, 10.0);
    if (!c.select(ids) ||
        !c.run(QStringLiteral("Mirror Copy=%1 3Point %2 %3 %4").arg(copy ? QStringLiteral("Yes") : QStringLiteral("No"), pt(p3[0]), pt(p3[1]), pt(p3[2])), true) ||
        !c.finish())
        return false;
    c.results << QStringLiteral("mirrored across the plane through %1 with normal %2%3").arg(pt(origin), vec(normal), copy ? QStringLiteral(" (copies; the originals stay)") : QString());
    return true;
}

// ------------------------------------------------------------------------------------------------- the table
struct Op {
    const char* name;
    bool (*run)(Ctx&, const QJsonObject&);
    QStringList args;      // besides op and dry_run
    const char* what;
    const char* example;   // JSON arguments
    const char* exampleNote;
};

const std::vector<Op>& ops()
{
    static const std::vector<Op> t = {
        {"drop", opDrop, {"id", "ids", "z", "onto"},
         "Drops objects straight down (or up) so each one's bottom is at z (default 0) or on a face (onto={id, face}, a face "
         "facing up); x and y stay. One Move per distance.",
         R"({"op": "drop", "ids": [2, 3, 4]})", "The bottoms of objects 2, 3 and 4 at z 0, each straight down."},
        {"place", opPlace, {"id", "ids", "onto", "center", "align_edge", "rotate"},
         "Puts an object on a flat face of another (onto={id, face}): turned so its bottom (its -Z side) faces the face, "
         "moved so it touches it; center=true (default) puts its centre over the face's centre (false: only moved onto the "
         "face's plane); align_edge={edge: i, to: j} turns it so its edge i lies along edge j of the other object and "
         "flush with it; rotate= degrees more about the face's normal. Rotate3D and Move.",
         R"({"op": "place", "id": 5, "onto": {"id": 1, "face": 1}, "center": true})", "Object 5 standing on face 1 of object 1 (its top), centred on it."},
        {"gap", opGap, {"id", "ids", "to", "distance", "direction"},
         "Moves a part so the gap between it and another (to=) is distance, measured as check's clearance (the nearest "
         "distance); along the line the gap is measured on (nearest points), or along direction=\"x\" | [x,y,z] (the part "
         "stays on its side). Answers the gap measured after. Move (more than one when the faces are not parallel).",
         R"({"op": "gap", "id": 5, "to": 4, "distance": 0.5})", "Part 5 moved so it is 0.5 clear of part 4."},
        {"align", opAlign, {"id", "ids", "side", "to", "value"},
         "Lines objects up: side=left | right (x), front | back (y), bottom | top (z), center_x | center_y | center_z, or "
         "center (x and y); to the group's extreme (or the group's centre), to another object (to=ID, which stays), or to "
         "a coordinate (value=). One Move per object.",
         R"({"op": "align", "ids": [2, 3, 4], "side": "left"})", "The left sides of 2, 3 and 4 at the leftmost one's x."},
        {"distribute", opDistribute, {"id", "ids", "axis", "spacing", "step"},
         "Spaces objects out along an axis (x, y or z; default the one they are spread most along), in their order along "
         "it: spacing= the gap between neighbours, step= centre to centre (the first stays), or neither: the first and last "
         "stay and the gaps become equal. One Move per object.",
         R"({"op": "distribute", "ids": [2, 3, 4], "axis": "x", "spacing": 10})", "2, 3 and 4 in a row along x with gaps of 10, the first one where it was."},
        {"pattern", opPattern, {"id", "ids", "feature", "linear", "polar"},
         "Copies objects (ids) or a feature of a solid (feature={id, feature}: a hole or a boss from list_features) along "
         "a line, linear={count, spacing, direction}, or round an axis, polar={count, angle (default 360), centre=[x,y,z] "
         "or about=ID, axis (default z)}; count includes the original. Objects: Copy or Rotate3D Copy=Yes; holes: CopyHole "
         "for each; bosses: DupFaceBorder of the top, copies of that curve, Boss from each.",
         R"({"op": "pattern", "feature": {"id": 1, "feature": 0}, "linear": {"count": 3, "spacing": 12, "direction": "y"}})",
         "Hole 0 of solid 1 and two copies of it 12 and 24 further along y."},
        {"respace", opRespace, {"id", "ids", "feature", "holes", "spacing", "keep"},
         "Changes a straight row of holes of a solid (feature= the row's pattern from list_features, or holes=[hole "
         "numbers]) to a new spacing, centre to centre; keep=first (default), last or center says which stays. MoveHole "
         "for each hole that moves; answers the spacing measured after.",
         R"({"op": "respace", "id": 1, "feature": 4, "spacing": 25})", "The holes of row 4 (a pattern of solid 1) 25 apart, the first one where it was."},
        {"mirror", opMirror, {"id", "ids", "feature", "plane", "origin", "about", "across", "copy"},
         "Mirrors objects (copy=true by default) or a feature of a solid (a hole: CopyHole to its mirror image; a boss: its "
         "top's outline mirrored and Boss) across a plane: plane=\"x\" (across x: the YZ plane), \"y\", \"z\" or {origin, "
         "normal}, through origin=[x,y,z], about=ID (that object's centre) or across={id, face} (that face's plane). A "
         "feature's plane goes through its solid's centre unless said. Mirror 3Point.",
         R"({"op": "mirror", "feature": {"id": 1, "feature": 0}, "plane": "x"})", "Hole 0 of solid 1 drilled again at its mirror image across the middle of the solid (along x)."},
    };
    return t;
}

const Op* opNamed(const QString& name)
{
    for (const Op& o : ops())
        if (name == QLatin1String(o.name)) return &o;
    return nullptr;
}

QStringList opNames()
{
    QStringList n;
    for (const Op& o : ops()) n << QLatin1String(o.name);
    return n;
}

}  // namespace

// ------------------------------------------------------------------------------------------------- the tool
QJsonObject intentTool()
{
    QJsonObject point{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}};
    QJsonObject direction{{"description", QStringLiteral("\"x\", \"-y\", \"z\" ... or [x, y, z].")},
                          {"anyOf", QJsonArray{QJsonObject{{"type", "string"}}, point}}};
    QJsonObject ref{{"description", QStringLiteral("An object's id or its name.")},
                    {"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "string"}}}}};
    QJsonObject faceRefSchema{{"type", "object"},
                              {"properties", QJsonObject{{"id", ref}, {"face", prop("integer", QStringLiteral("The face's number (list_faces)."))}}},
                              {"required", QJsonArray{"id", "face"}}};
    QJsonObject onto = faceRefSchema, across = faceRefSchema;
    onto["description"] = QStringLiteral("place, drop: a face of another object, {\"id\": 4, \"face\": 2} (list_faces).");
    across["description"] = QStringLiteral("mirror: across this flat face's plane, {\"id\": 4, \"face\": 2}.");
    QJsonObject feature{{"type", "object"},
                        {"description", QStringLiteral("pattern, mirror: a hole or boss of a solid, {\"id\": 1, \"feature\": 0} (list_features). "
                                                       "respace: the row's pattern number (an integer) with id= the solid.")},
                        {"properties", QJsonObject{{"id", ref}, {"feature", prop("integer", QStringLiteral("The feature's number (list_features)."))}}}};
    QJsonObject featureAny{{"description", feature.value(QStringLiteral("description"))},
                           {"anyOf", QJsonArray{feature, QJsonObject{{"type", "integer"}}}}};
    QJsonObject ids{{"type", "array"}, {"items", ref}, {"description", QStringLiteral("The objects (ids or names).")}};
    QJsonObject alignEdge{{"type", "object"},
                          {"description", QStringLiteral("place: {\"edge\": i, \"to\": j}: edge i of the placed object (list_edges) along edge j of onto's object, flush.")},
                          {"properties", QJsonObject{{"edge", prop("integer", QStringLiteral("Edge of the placed object."))},
                                                     {"to", prop("integer", QStringLiteral("Edge of the object under it."))}}}};
    QJsonObject linear{{"type", "object"},
                       {"description", QStringLiteral("pattern: {\"count\": 4, \"spacing\": 20, \"direction\": \"x\"} (count includes the original; spacing centre to centre).")},
                       {"properties", QJsonObject{{"count", prop("integer", QStringLiteral("How many in all."))},
                                                  {"spacing", prop("number", QStringLiteral("Centre to centre."))},
                                                  {"direction", direction}}}};
    QJsonObject centreP = point;
    centreP["description"] = QStringLiteral("The centre of the ring.");
    QJsonObject polar{{"type", "object"},
                      {"description", QStringLiteral("pattern: {\"count\": 6, \"angle\": 360, \"centre\": [0,0,0] or \"about\": ID, \"axis\": \"z\"}.")},
                      {"properties", QJsonObject{{"count", prop("integer", QStringLiteral("How many in all."))},
                                                 {"angle", prop("number", QStringLiteral("Degrees filled (default 360)."))},
                                                 {"centre", centreP},
                                                 {"about", ref},
                                                 {"axis", direction}}}};
    QJsonObject plane{{"description", QStringLiteral("mirror: \"x\" (the plane across x), \"y\", \"z\", or {\"origin\": [x,y,z], \"normal\": [x,y,z]}.")},
                      {"anyOf", QJsonArray{QJsonObject{{"type", "string"}},
                                           QJsonObject{{"type", "object"}, {"properties", QJsonObject{{"origin", point}, {"normal", point}}}}}}};
    QJsonObject origin = point;
    origin["description"] = QStringLiteral("mirror: a point on the plane.");
    QJsonObject dir = direction;
    dir["description"] = QStringLiteral("gap: move along this line (\"x\", \"-y\" ... or [x, y, z]); left out: along the nearest points.");
    QJsonObject sides{{"type", "string"},
                      {"enum", QJsonArray{"left", "right", "front", "back", "bottom", "top", "center_x", "center_y", "center_z", "center"}},
                      {"description", QStringLiteral("align: which side lines up.")}};
    QJsonObject to = ref;
    to["description"] = QStringLiteral("gap: the other part (stays). align: the object lined up with (stays).");
    QJsonObject about = ref;
    about["description"] = QStringLiteral("mirror: the plane goes through this object's centre.");
    QJsonObject holes{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("respace: the holes' numbers (list_features), instead of feature=.")}};
    QJsonObject idOne = ref;
    idOne["description"] = QStringLiteral("The object (id or name): the one placed, moved, or the solid whose holes are respaced.");
    QJsonObject props{
        {"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray::fromStringList(opNames())},
                           {"description", QStringLiteral("Which intent; describe_tool intent lists each with its arguments; describe_tool name=intent op=NAME gives one in full with an example.")}}},
        {"dry_run", prop("boolean", QStringLiteral("true: done on a copy and answered; the model stays as it was."))},
        {"id", idOne},
        {"ids", ids},
        {"onto", onto},
        {"center", prop("boolean", QStringLiteral("place: its centre over the face's centre (default true)."))},
        {"align_edge", alignEdge},
        {"rotate", prop("number", QStringLiteral("place: degrees more about the face's normal."))},
        {"z", prop("number", QStringLiteral("drop: the height the bottoms go to (default 0)."))},
        {"to", to},
        {"distance", prop("number", QStringLiteral("gap: the gap wanted (check's clearance)."))},
        {"direction", dir},
        {"side", sides},
        {"value", prop("number", QStringLiteral("align: line up at this coordinate."))},
        {"axis", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"x", "y", "z"}}, {"description", QStringLiteral("distribute: along x, y or z.")}}},
        {"spacing", prop("number", QStringLiteral("distribute: the gap between neighbours. respace: the new spacing, centre to centre."))},
        {"step", prop("number", QStringLiteral("distribute: centre to centre."))},
        {"feature", featureAny},
        {"holes", holes},
        {"keep", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"first", "last", "center"}}, {"description", QStringLiteral("respace: which hole stays (default first).")}}},
        {"linear", linear},
        {"polar", polar},
        {"plane", plane},
        {"origin", origin},
        {"about", about},
        {"across", across},
        {"copy", prop("boolean", QStringLiteral("mirror: keep the originals (default true)."))},
    };
    return {{"name", "intent"},
            {"description",
             QStringLiteral("Says what is wanted instead of how: one call places, drops, aligns, spaces out, patterns, respaces or mirrors "
                            "parts and features by ids, faces, edges, features and names, with no coordinates to work out. op= picks the "
                            "intent: place (an object onto another's face), drop (bottoms down to z 0 or a face), gap (a clearance between "
                            "two parts), align, distribute, pattern (objects, holes or bosses, linear or polar), respace (a row of holes), "
                            "mirror (objects, a hole or a boss). Sophicfire runs existing commands for it (Move, Rotate3D, Copy, Mirror, "
                            "CopyHole, MoveHole, Boss ...), shown in its history marked [AI], as ONE undo step; a step that fails takes it "
                            "all back. The answer lists the new and changed objects, what was measured after, and the commands it ran (run "
                            "them yourself to do it differently). dry_run=true answers the same on a copy and leaves the model as it was. "
                            "describe_tool intent lists every op with its arguments; describe_tool name=intent op=NAME gives one in full with an example. Modeling permission.")},
            {"inputSchema", QJsonObject{{"type", "object"}, {"properties", props}, {"required", QJsonArray{"op"}}}}};
}

const char* const kIntentInstructions =
    "\n\nIntents: to put parts in place, say what you want with intent instead of working out coordinates and moves: "
    "intent op=drop ids=[2, 3, 4] (their bottoms to z 0); op=place id=5 onto={\"id\": 1, \"face\": 1} center=true (on that "
    "face, centred; align_edge={\"edge\": 3, \"to\": 7} lines it up with an edge); op=gap id=5 to=4 distance=0.5; op=align "
    "side=left / op=distribute spacing=10; op=pattern (objects, or feature={\"id\": 1, \"feature\": 0} a hole or boss) "
    "linear={count, spacing, direction} or polar={count, centre, axis}; op=respace id=1 feature=4 spacing=25 (a row of "
    "holes); op=mirror plane=\"x\" about=ID. Each is ONE undo step, dry_run=true previews it, and the answer lists the "
    "commands it ran. describe_tool intent lists every op; describe_tool name=intent op=NAME shows one with an example.";

QJsonArray intentOpsDescribed()
{
    QJsonArray out;
    for (const Op& o : ops())
        out.append(QJsonObject{{"op", QLatin1String(o.name)},
                               {"arguments", QJsonArray::fromStringList(o.args)},
                               {"what", QString::fromUtf8(o.what)},
                               {"example", QJsonObject{{"arguments", QJsonDocument::fromJson(o.example).object()}, {"what_it_does", QString::fromUtf8(o.exampleNote)}}}});
    return out;
}

QJsonObject intentExample()
{
    const Op& o = ops().front();
    return {{"arguments", QJsonDocument::fromJson(o.example).object()}, {"what_it_does", QString::fromUtf8(o.exampleNote)}};
}

QString intentArgumentsError(const QJsonObject& a)
{
    const QString name = a.value(QStringLiteral("op")).toString();
    const Op* o = opNamed(name);
    if (!o)
        return QStringLiteral("error: intent needs op=, one of %1 (describe_tool intent lists them; describe_tool name=intent op=NAME shows one with an example). Nothing was done.")
            .arg(opNames().join(QStringLiteral(", ")));
    QStringList unknown;
    for (auto it = a.begin(); it != a.end(); ++it)
        if (it.key() != u"op" && it.key() != u"dry_run" && !o->args.contains(it.key())) unknown << it.key();
    if (!unknown.isEmpty())
        return QStringLiteral("error: intent op=%1 does not know %2 %3 (its arguments: %4, dry_run; describe_tool name=intent op=%1 shows them with an example). Nothing was done.")
            .arg(name, unknown.size() == 1 ? QStringLiteral("the argument") : QStringLiteral("the arguments"), unknown.join(QStringLiteral(", ")),
                 o->args.join(QStringLiteral(", ")));
    return {};
}

QJsonObject intentCall(const IntentHost& host, const QJsonObject& a)
{
    if (const QString why = intentArgumentsError(a); !why.isEmpty()) return textResult(why, true);
    const QString name = a.value(QStringLiteral("op")).toString();
    const Op* o = opNamed(name);
    const bool dry = a.value(QStringLiteral("dry_run")).toBool(false);
    const QString label = QStringLiteral("intent %1").arg(name);
    // The objects before, to tell what the intent made and changed.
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
    Ctx c(host, name);
    o->run(c, a);
    // A command left waiting is stopped (it would be a failure: the intent did not finish it).
    if (c.ok() && c.waiting) c.fail(QStringLiteral("%1 was left waiting").arg(c.waitingFor));
    const QHash<qint64, QJsonObject> after = sceneNow();
    QStringList objects;
    for (auto it = after.begin(); it != after.end(); ++it) {
        const auto was = before.constFind(it.key());
        QStringList size;
        for (const auto& v : it->value(QStringLiteral("size")).toArray()) size << num(v.toDouble());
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
    // Its commands, for the undo step's name.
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
    if (!c.results.isEmpty()) out << QStringLiteral("result:") << c.results;
    for (const QString& n : c.notes) out << QStringLiteral("note: ") + n;
    if (c.ok()) {
        out << (dry ? QStringLiteral("objects it would make or change (ids as a run makes them):") : QStringLiteral("objects:"));
        if (objects.isEmpty()) out << QStringLiteral("  none new, changed or removed");
        for (const QString& l : objects) out << QStringLiteral("  ") + l;
    }
    out << QStringLiteral("commands (what the intent ran, in order; the same calls do it by hand):");
    for (const QString& cmd : c.commands) out << QStringLiteral("  ") + cmd;
    if (c.commands.isEmpty()) out << QStringLiteral("  (none: nothing needed doing)");
    return textResult(out.join(QLatin1Char('\n')), !c.ok());
}

}  // namespace dnmcp
