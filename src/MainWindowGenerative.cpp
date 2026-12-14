// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of the Generative commands (docs/commands/equal_distance.md): their shared panel (GenerativePanel)
// takes the right-hand panel stack while one runs (Prompt::panel), and a double click on what one made runs it again on
// that object, with its settings (GenRecord).
#include "MainWindow.h"

#include <QStackedWidget>
#include <QTimer>

#include "GenerativePanel.h"
#include "core/GenRecord.h"
#include "core/TraceryPanels.h"

void MainWindow::updateGenerativePanel()
{
    const bool on = m_runner.active() && m_runner.prompt().panel;
    if (!on) {
        if (m_generativePanel && m_panels && m_panels->currentWidget() == m_generativePanel) showPanel(m_generativePanelBefore);
        return;
    }
    if (!m_panels) return;
    if (!m_generativePanel) {
        m_generativePanel = new GenerativePanel(m_runner, [this] { replayHover(); }, m_panels);
        m_panels->addWidget(m_generativePanel);
    }
    if (m_panels->currentWidget() != m_generativePanel) {
        m_generativePanelBefore = std::max(0, m_panels->currentIndex());
        m_panels->setCurrentWidget(m_generativePanel);
    }
    m_generativePanel->refresh();
}

bool MainWindow::generativeDoubleClick(std::uint64_t id)
{
    const dn::Object* o = id ? m_doc.find(id) : nullptr;
    const auto r = o ? dn::genRecordOf(*o->geometry) : std::nullopt;
    if (!r) {
        // A tracery design, pattern or solid opens again with its panel too (docs/commands/tracery.md section 18).
        const auto again = o ? dn::tracery::traceryAgainCommand(m_doc, id) : std::nullopt;
        if (!again) return false;
        QTimer::singleShot(0, this, [this, again] {
            if (!m_runner.active()) m_runner.start(again->first, again->second);
        });
        return true;
    }
    QTimer::singleShot(0, this, [this, id, command = r->command] {
        if (!m_runner.active()) m_runner.start(command, std::to_string(id));
    });
    return true;
}
