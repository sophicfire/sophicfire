// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44G (docs/commands/diagram.md, section 15): picking points in the model for another window. The Analysis window's
// viewpoints and targets were point objects selected first (42A's leftover); now its Pick buttons hand the main window
// over to a small point-pick mode: each click in a viewport is a point (object snaps apply; else the face under the
// cursor; else the construction plane), x,y,z typed on the command line is one too; Enter or a right click ends it and
// hands the points back, Esc cancels. No command runs and nothing is added to the model.
#include <QRegularExpression>

#include "Language.h"
#include "MainWindow.h"
#include "ViewportWidget.h"

void MainWindow::startPointPick(const QString& what, std::function<void(const std::vector<ON_3dPoint>&, bool)> done)
{
    if (m_pointPick.active) endPointPick(false);
    if (m_runner.active()) m_runner.input(dn::Input::escape());  // a command waiting would take the clicks
    m_pointPick.active = true;
    m_pointPick.what = what;
    m_pointPick.points.clear();
    m_pointPick.done = std::move(done);
    raise();
    activateWindow();
    say(qtr("Pick %1: click points in a view (snaps apply) or type x,y,z; Enter or a right click when done, Esc to cancel.", what));
}

bool MainWindow::pointPickClick(ViewportWidget* v, const QPointF& screen, const ON_3dPoint& onCPlane)
{
    if (!m_pointPick.active) return false;
    ON_3dPoint p = ON_3dPoint::UnsetPoint;
    if (v) {
        if (const dn::SnapResult snap = snapAt(v, screen)) p = snap.point;
        else if (const dn::SubRef f = faceUnder(v, screen)) p = f.at;  // on the face under the cursor (a roof, a facade)
    }
    if (!p.IsValid()) p = onCPlane;
    if (!p.IsValid()) return true;
    pointPickAdd(p);
    return true;
}

void MainWindow::pointPickAdd(const ON_3dPoint& p)
{
    if (!m_pointPick.active) return;
    m_pointPick.points.push_back(p);
    say(qtr("%1 %2: %3, %4, %5 (Enter when done, Esc to cancel)", m_pointPick.what, QString::number(m_pointPick.points.size()), QString::number(p.x, 'g', 7),
            QString::number(p.y, 'g', 7), QString::number(p.z, 'g', 7)));
}

bool MainWindow::pointPickTyped(const QString& text)
{
    if (!m_pointPick.active) return false;
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        endPointPick(true);
        return true;
    }
    static const QRegularExpression num(QStringLiteral("^\\s*(-?[0-9.eE+-]+)\\s*,\\s*(-?[0-9.eE+-]+)\\s*(?:,\\s*(-?[0-9.eE+-]+))?\\s*$"));
    const auto m = num.match(t);
    bool okx = false, oky = false, okz = true;
    double x = 0, y = 0, z = 0;
    if (m.hasMatch()) {
        x = m.captured(1).toDouble(&okx), y = m.captured(2).toDouble(&oky);
        if (!m.captured(3).isEmpty()) z = m.captured(3).toDouble(&okz);
    }
    if (okx && oky && okz) pointPickAdd(ON_3dPoint(x, y, z));
    else say(qtr("Pick %1: type a point as x,y,z, or press Enter when done (Esc cancels).", m_pointPick.what));
    return true;
}

void MainWindow::endPointPick(bool keep)
{
    if (!m_pointPick.active) return;
    PointPick was = std::move(m_pointPick);
    m_pointPick = PointPick{};
    if (keep) say(qtr("%1: %2 points picked.", was.what, QString::number(was.points.size())));
    else say(qtr("Pick %1: cancelled.", was.what));
    if (was.done) was.done(was.points, keep);
}
