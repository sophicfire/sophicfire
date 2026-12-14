// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Construction history in the window (docs/commands/history.md): the status bar's Record History button (a click: the
// next command records history; a right click: Always), history's messages on the command line, and children following
// a control point drag live (at most ten times a second once working them out is slow).
#include "MainWindow.h"
#include "Language.h"

#include <chrono>
#include <functional>

#include <QMouseEvent>

#include <QStatusBar>
#include <QToolButton>

#include "ViewportWidget.h"
#include "core/History.h"
#include "core/Picking.h"

namespace {
// A right press on the button: calls `f` (the button itself only answers the left one).
class RightPress : public QObject {
public:
    RightPress(QObject* parent, std::function<void()> f) : QObject(parent), m_f(std::move(f)) {}
    bool eventFilter(QObject*, QEvent* e) override
    {
        if (e->type() == QEvent::MouseButtonPress && static_cast<QMouseEvent*>(e)->button() == Qt::RightButton) {
            m_f();
            return true;
        }
        if (e->type() == QEvent::ContextMenu) return true;
        return false;
    }

private:
    std::function<void()> m_f;
};

double nowMs()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}
}  // namespace

void MainWindow::installHistoryHooks()
{
    dn::setHistoryMessages([this](const std::string& s) { say(QString::fromStdString(s)); });
    for (QToolButton* b : statusBar()->findChildren<QToolButton*>())
        if (b->text() == qtr(QStringLiteral("Record History"))) m_historyButton = b;
    if (m_historyButton) {
        connect(m_historyButton, &QToolButton::clicked, this, [this](bool on) {
            dn::HistorySettings& s = dn::historySettings();
            s.record = on;
            if (!on) s.always = false;
            syncHistoryButton();
        });
        m_historyButton->installEventFilter(new RightPress(m_historyButton, [this] { toggleHistoryAlways(); }));
    }
    dn::setHistorySettingsChanged([this] { syncHistoryButton(); });
    syncHistoryButton();
}

void MainWindow::toggleHistoryAlways()
{
    dn::HistorySettings& s = dn::historySettings();
    s.always = !s.always;
    s.record = s.always;
    syncHistoryButton();
    say(s.always ? qtr("Record History: Always") : qtr("Record History: off"));
}

void MainWindow::syncHistoryButton()
{
    if (!m_historyButton) return;
    const dn::HistorySettings& s = dn::historySettings();
    QSignalBlocker block(m_historyButton);
    m_historyButton->setChecked(s.record || s.always);
    m_historyButton->setStyleSheet(s.always ? QStringLiteral("QToolButton { font-weight: bold; background: #c8d8f0; text-decoration: underline; }")
                                            : QStringLiteral("QToolButton:checked { font-weight: bold; background: #dcdcdc; }"));
    m_historyButton->setToolTip(s.always ? qtr("Record History: always recording (right click to turn off)")
                                         : qtr("Record History: the next command that supports history records it (right click: always record)"));
}

void MainWindow::showHistoryFollowing(const std::map<dn::ObjectId, std::shared_ptr<const ON_Geometry>>& moved, dn::Preview& pv)
{
    if (moved.empty()) return;
    const double t = nowMs();
    if (m_historyThrottle.due(t)) {
        m_historyLive.clear();
        for (const auto& [id, g] : dn::historyFollowing(m_doc, moved)) m_historyLive.push_back(g);
        m_historyThrottle.done(t, nowMs() - t);
    }
    for (const auto& g : m_historyLive)
        for (auto& piece : dn::wireframe(*g)) pv.shapes.push_back(std::move(piece));
}
