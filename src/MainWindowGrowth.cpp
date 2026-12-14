// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of DiffGrowth (batch 18, docs/commands/differential_growth.md): Space with an empty command line
// types Prompt::spaceTyped ("Pause"). The growth itself runs as the command's background work (CommandRunner::poll, the
// window's 30 ms timer), and its drag brush uses the terrain brush's drags (Prompt::brushDrag, MainWindowTerrain.cpp).
// While DiffGrowth runs, its panel (GrowthPanel) takes the right-hand panel stack, as Sculpt's does, and gives the panel
// that was there back when it ends.
#include "MainWindow.h"

#include <QKeyEvent>
#include <QLineEdit>
#include <QStackedWidget>
#include <QTimer>

#include "GrowthPanel.h"
#include "ViewportWidget.h"

bool MainWindow::spaceTypedEvent(QObject* watched, QEvent* event)
{
    if (event->type() != QEvent::KeyPress || !m_runner.active() || m_runner.prompt().spaceTyped.empty()) return false;
    auto* e = static_cast<QKeyEvent*>(event);
    if (e->key() != Qt::Key_Space || e->modifiers() != Qt::NoModifier || e->isAutoRepeat()) return false;
    if (watched != m_prompt && !qobject_cast<ViewportWidget*>(watched)) return false;
    if (!m_prompt->text().isEmpty()) return false;
    m_runner.typed(m_runner.prompt().spaceTyped);
    replayHover();
    return true;
}

void MainWindow::updateGrowthPanel()
{
    const bool on = m_runner.active() && m_runner.runningName() == "DiffGrowth";
    if (!on) {
        if (m_growthPanel && m_panels && m_panels->currentWidget() == m_growthPanel) showPanel(m_growthPanelBefore);
        return;
    }
    if (!m_panels) return;
    if (!m_growthPanel) {
        m_growthPanel = new GrowthPanel(
            [this](const QString& text) {
                if (!m_runner.active() || m_runner.runningName() != "DiffGrowth") return;
                m_runner.typed(text.toStdString());
                replayHover();
            },
            [this] {
                if (m_runner.active() && m_runner.runningName() == "DiffGrowth") m_runner.input(dn::Input::enter());
            },
            m_panels);
        m_panels->addWidget(m_growthPanel);
        // The count of points and the generation, a few times a second while it shows.
        auto* timer = new QTimer(m_growthPanel);
        timer->setInterval(200);
        connect(timer, &QTimer::timeout, this, [this] {
            if (!m_growthPanel->isVisible() || !m_runner.active() || m_runner.runningName() != "DiffGrowth") return;
            m_growthPanel->setReadout(QString::fromStdString(m_runner.preview(ON_3dPoint::UnsetPoint).readout));
        });
        timer->start();
    }
    if (m_panels->currentWidget() != m_growthPanel) {
        m_growthPanelBefore = std::max(0, m_panels->currentIndex());
        m_panels->setCurrentWidget(m_growthPanel);
    }
    m_growthPanel->refresh(m_runner.prompt());
    m_growthPanel->setReadout(QString::fromStdString(m_runner.preview(ON_3dPoint::UnsetPoint).readout));
}
