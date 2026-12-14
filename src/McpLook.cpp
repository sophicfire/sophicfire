// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "McpLook.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>

namespace dnmcp::look {

namespace {

struct Vec {
    double x = 0, y = 0, z = 0;
};

Vec vecOf(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    return {a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()};
}

double length(const Vec& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
Vec minus(const Vec& a, const Vec& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

// A number as a person writes it: a few digits, no "-0", no "1e-17" for a zero.
QString num(double v, double scale = 1)
{
    if (std::abs(v) < 1e-9 * std::max(1.0, std::abs(scale))) v = 0;
    return QString::number(v, 'g', 5);
}

QString point(const Vec& p, double scale) { return num(p.x, scale) + QLatin1Char(',') + num(p.y, scale) + QLatin1Char(',') + num(p.z, scale); }

QString direction(const Vec& d)
{
    const double l = length(d);
    if (l <= 0) return QStringLiteral("0,0,0");
    return point({d.x / l, d.y / l, d.z / l}, 1);
}

// The angle between two directions, in degrees.
double angle(const Vec& a, const Vec& b)
{
    const double la = length(a), lb = length(b);
    if (la <= 0 || lb <= 0) return 0;
    const double c = std::clamp((a.x * b.x + a.y * b.y + a.z * b.z) / (la * lb), -1.0, 1.0);
    return std::acos(c) * 180.0 / std::numbers::pi;
}

QString times(double ratio) { return QString::number(ratio >= 1 ? ratio : 1 / ratio, 'f', ratio > 0.5 && ratio < 2 ? 2 : 1) + QLatin1Char('x'); }

// How one viewport's camera moved; empty when it did not.
QString cameraChange(const QJsonObject& a, const QJsonObject& b)
{
    QStringList parts;
    const bool persp = b.value(QStringLiteral("perspective")).toBool();
    if (persp != a.value(QStringLiteral("perspective")).toBool()) parts << (persp ? QStringLiteral("now a perspective view") : QStringLiteral("now a parallel view"));
    const Vec da = vecOf(a.value(QStringLiteral("direction"))), db = vecOf(b.value(QStringLiteral("direction")));
    const double turned = angle(da, db);
    if (turned > 0.05) parts << QStringLiteral("turned %1° (now looking along %2)").arg(QString::number(turned, 'f', turned < 10 ? 1 : 0), direction(db));
    if (persp) {
        const double d0 = a.value(QStringLiteral("distance")).toDouble(), d1 = b.value(QStringLiteral("distance")).toDouble();
        if (d0 > 0 && d1 > 0 && std::abs(d1 / d0 - 1) > 1e-3)
            parts << QStringLiteral("%1 %2 (distance to the target %3 -> %4)").arg(times(d1 / d0), d1 > d0 ? QStringLiteral("farther") : QStringLiteral("closer"), num(d0), num(d1));
        const double l0 = a.value(QStringLiteral("lens")).toDouble(), l1 = b.value(QStringLiteral("lens")).toDouble();
        if (l0 > 0 && l1 > 0 && std::abs(l1 - l0) > 1e-6 * l0) parts << QStringLiteral("lens %1 -> %2 mm").arg(num(l0), num(l1));
        const Vec t0 = vecOf(a.value(QStringLiteral("target"))), t1 = vecOf(b.value(QStringLiteral("target")));
        const double scale = std::max(d0, d1);
        if (length(minus(t1, t0)) > 1e-6 * std::max(1.0, scale)) parts << QStringLiteral("target %1 -> %2").arg(point(t0, scale), point(t1, scale));
        else if (parts.isEmpty()) {
            const Vec e0 = vecOf(a.value(QStringLiteral("eye"))), e1 = vecOf(b.value(QStringLiteral("eye")));
            if (length(minus(e1, e0)) > 1e-6 * std::max(1.0, scale)) parts << QStringLiteral("eye %1 -> %2").arg(point(e0, scale), point(e1, scale));
        }
    } else {
        const double p0 = a.value(QStringLiteral("pixels_per_unit")).toDouble(), p1 = b.value(QStringLiteral("pixels_per_unit")).toDouble();
        if (p0 > 0 && p1 > 0 && std::abs(p1 / p0 - 1) > 1e-3)
            parts << QStringLiteral("zoomed %1 %2 (%3 -> %4 pixels a unit)").arg(p1 > p0 ? QStringLiteral("in") : QStringLiteral("out"), times(p1 / p0), num(p0), num(p1));
        const Vec c0 = vecOf(a.value(QStringLiteral("centre"))), c1 = vecOf(b.value(QStringLiteral("centre")));
        const double scale = p1 > 0 ? 1000 / p1 : 1;  // about the width shown
        if (length(minus(c1, c0)) > 1e-6 * std::max(1.0, scale)) parts << QStringLiteral("centre %1 -> %2").arg(point(c0, scale), point(c1, scale));
    }
    return parts.join(QStringLiteral(", "));
}

QString things(int n, const char* one, const char* many) { return QStringLiteral("%1 %2").arg(n).arg(QLatin1String(n == 1 ? one : many)); }

QString selectionText(const QJsonObject& o)
{
    QStringList s;
    if (const int n = o.value(QStringLiteral("selected")).toInt()) s << things(n, "object", "objects");
    if (const int n = o.value(QStringLiteral("points")).toInt()) s << things(n, "control point", "control points");
    if (const int n = o.value(QStringLiteral("subd_parts")).toInt()) s << things(n, "SubD part", "SubD parts");
    if (const int n = o.value(QStringLiteral("parts")).toInt()) s << things(n, "face or edge", "faces and edges");
    return s.isEmpty() ? QStringLiteral("nothing") : s.join(QStringLiteral(", "));
}

QJsonObject byTitle(const QJsonArray& viewports, const QString& title)
{
    for (const auto& v : viewports)
        if (v.toObject().value(QStringLiteral("title")).toString() == title) return v.toObject();
    return {};
}

QStringList shownViewports(const QJsonArray& viewports)
{
    QStringList out;
    for (const auto& v : viewports)
        if (v.toObject().value(QStringLiteral("shown")).toBool()) out << v.toObject().value(QStringLiteral("title")).toString();
    return out;
}

}  // namespace

Changes changes(const QJsonObject& before, const QJsonObject& after)
{
    Changes c;
    if (before.isEmpty() || after.isEmpty()) return c;
    const QJsonArray va = before.value(QStringLiteral("viewports")).toArray(), vb = after.value(QStringLiteral("viewports")).toArray();

    // Which viewports are shown (OneView, MaxViewport, CloseViewport, 4View ...) and which is active.
    const QStringList shownA = shownViewports(va), shownB = shownViewports(vb);
    if (shownA != shownB)
        c.screen << QStringLiteral("viewports shown: %1 -> %2").arg(shownA.isEmpty() ? QStringLiteral("none") : shownA.join(QStringLiteral(", ")),
                                                                    shownB.isEmpty() ? QStringLiteral("none") : shownB.join(QStringLiteral(", ")));
    const QString activeA = before.value(QStringLiteral("active")).toString(), activeB = after.value(QStringLiteral("active")).toString();
    if (activeA != activeB) c.screen << QStringLiteral("active viewport: %1 -> %2").arg(activeA.isEmpty() ? QStringLiteral("none") : activeA, activeB);

    // Each viewport's display mode and camera (the shown ones; one hidden before and shown now counts as shown).
    // The same viewports (in the window's order) are matched by place: a view command renames one (NortheastView turns
    // Perspective into Northeast); otherwise by title.
    const bool samePlaces = va.size() == vb.size();
    for (qsizetype i = 0; i < vb.size(); ++i) {
        const QJsonObject b = vb.at(i).toObject();
        QString title = b.value(QStringLiteral("title")).toString();
        const QJsonObject a = samePlaces ? va.at(i).toObject() : byTitle(va, title);
        if (a.isEmpty() || !b.value(QStringLiteral("shown")).toBool()) continue;
        if (const QString was = a.value(QStringLiteral("title")).toString(); was != title) title += QStringLiteral(" (was %1)").arg(was);
        const QString ma = a.value(QStringLiteral("mode")).toString(), mb = b.value(QStringLiteral("mode")).toString();
        if (ma != mb) c.screen << QStringLiteral("display %1: %2 -> %3").arg(title, ma, mb);
        if (const QString moved = cameraChange(a, b); !moved.isEmpty()) c.screen << QStringLiteral("view %1: %2").arg(title, moved);
    }

    // The selection.
    const QString sa = selectionText(before), sb = selectionText(after);
    if (sa != sb) c.screen << QStringLiteral("selection: %1 selected -> %2").arg(sa, sb);

    // The side panel.
    const bool pa = before.value(QStringLiteral("panel_shown")).toBool(), pb = after.value(QStringLiteral("panel_shown")).toBool();
    const QString na = before.value(QStringLiteral("panel")).toString(), nb = after.value(QStringLiteral("panel")).toString();
    if (!pa && pb) c.screen << QStringLiteral("panel: the side panel is shown, at %1").arg(nb);
    else if (pa && !pb) c.screen << QStringLiteral("panel: the side panel is hidden (it was at %1)").arg(na);
    else if (pb && na != nb) c.screen << QStringLiteral("panel: %1 shown in the side panel (was %2)").arg(nb, na);

    // Card 77N: the node graph (NodeSet and other edits of it): nodes added, removed and changed, links made and cut. Said
    // only when both answers have it (the editor is made when first used: then every node there is new).
    if (after.contains(QStringLiteral("nodes"))) {
        const QJsonObject na0 = before.value(QStringLiteral("nodes")).toObject(), nb0 = after.value(QStringLiteral("nodes")).toObject();
        QStringList added, removed, edited;
        auto named = [](const QString& id, const QJsonValue& v) { return QStringLiteral("%1 (%2)").arg(id, v.toArray().at(0).toString()); };
        for (auto it = nb0.begin(); it != nb0.end(); ++it) {
            if (!na0.contains(it.key())) added << named(it.key(), it.value());
            else if (na0.value(it.key()) != it.value()) edited << named(it.key(), it.value());
        }
        for (auto it = na0.begin(); it != na0.end(); ++it)
            if (!nb0.contains(it.key())) removed << named(it.key(), it.value());
        auto missing = [](const QJsonArray& from, const QJsonArray& in) {
            QStringList out;
            for (const auto& l : from)
                if (!in.contains(l)) out << l.toString();
            return out;
        };
        const QJsonArray la = before.value(QStringLiteral("node_links")).toArray(), lb = after.value(QStringLiteral("node_links")).toArray();
        QStringList what;
        auto tell = [&](QStringList l, const char* one, const char* many, const QString& done) {
            if (l.isEmpty()) return;
            const qsizetype n = l.size();
            if (n > 8) l = l.mid(0, 8) << QStringLiteral("... %1 in all").arg(n);
            what << QStringLiteral("%1 %2 %3").arg(QLatin1String(n == 1 ? one : many), l.join(QStringLiteral(", ")), done);
        };
        tell(added, "node", "nodes", QStringLiteral("added"));
        tell(edited, "node", "nodes", QStringLiteral("changed"));
        tell(removed, "node", "nodes", QStringLiteral("removed"));
        tell(missing(lb, la), "link", "links", QStringLiteral("made"));
        tell(missing(la, lb), "link", "links", QStringLiteral("cut"));
        if (!what.isEmpty()) c.screen << QStringLiteral("node graph: %1").arg(what.join(QStringLiteral("; ")));
    }

    // Windows opened and closed, by title.
    auto titles = [](const QJsonObject& o) {
        QHash<QString, bool> out;  // title -> modal
        for (const auto& w : o.value(QStringLiteral("windows")).toArray())
            out.insert(w.toObject().value(QStringLiteral("title")).toString(), w.toObject().value(QStringLiteral("modal")).toBool());
        return out;
    };
    const QHash<QString, bool> wa = titles(before), wb = titles(after);
    for (const auto& w : after.value(QStringLiteral("windows")).toArray()) {
        const QString t = w.toObject().value(QStringLiteral("title")).toString();
        if (wa.contains(t)) continue;
        if (wb.value(t))
            c.windows << QStringLiteral("window opened: \"%1\" (it waits for an answer: the windows tool lists its fields and buttons, "
                                        "set fills a field, press presses a button such as OK or Cancel)").arg(t);
        else
            c.windows << QStringLiteral("window opened: \"%1\" (it stays open beside the model: the windows tool lists its fields and "
                                        "buttons, set fills a field, press presses a button; press Close, or OK / Cancel, to close it)").arg(t);
    }
    for (const auto& w : before.value(QStringLiteral("windows")).toArray()) {
        const QString t = w.toObject().value(QStringLiteral("title")).toString();
        if (!wb.contains(t)) c.windows << QStringLiteral("window closed: \"%1\"").arg(t);
    }
    return c;
}

QString nothingChangedLine()
{
    return QStringLiteral("nothing changed: no object, and the selection, views, display modes, side panel, windows and node graph are as they were");
}

bool isLookLine(const QString& line)
{
    static const QRegularExpression re(QStringLiteral(
        "^(view [^:]+: |display [^:]+: |viewports shown: |active viewport: |selection: |panel: |node graph: |window opened: |window closed: |nothing changed: )"));
    return re.match(line).hasMatch();
}

}  // namespace dnmcp::look
