// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of FoldedShell (batch 18, docs/commands/folded_shell.md, 修正 2026-11-17): its panel (FoldedShellPanel)
// takes the right-hand panel stack while the command shapes the shell (Prompt::foldedShell), as Sculpt's brush panel does,
// and the panel shown before comes back when it ends. The shaping itself is the command's background work (Command::poll,
// the window's timer); Space pauses it (Prompt::spaceTyped, MainWindowGrowth.cpp).
#include "MainWindow.h"

#include <QStackedWidget>

#include "FoldedShellPanel.h"
#include "GenerativePanel.h"

void MainWindow::updateFoldedShellPanel()
{
    const bool on = m_runner.active() && m_runner.prompt().foldedShell;
    if (!on) {
        if (m_foldedShellPanel && m_panels && m_panels->currentWidget() == m_foldedShellPanel) showPanel(m_foldedShellPanelBefore);
        return;
    }
    if (!m_panels) return;
    if (!m_foldedShellPanel) {
        m_foldedShellPanel = new FoldedShellPanel(m_runner, [this] { replayHover(); }, m_panels);
        m_panels->addWidget(m_foldedShellPanel);
    }
    if (m_panels->currentWidget() != m_foldedShellPanel) {
        // From the first prompt's panel (the Generative one): what was shown before that one comes back at the end.
        m_foldedShellPanelBefore = m_generativePanel && m_panels->currentWidget() == m_generativePanel ? m_generativePanelBefore : std::max(0, m_panels->currentIndex());
        m_panels->setCurrentWidget(m_foldedShellPanel);
    }
    m_foldedShellPanel->refresh();
}
