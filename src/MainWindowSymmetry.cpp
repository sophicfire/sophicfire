// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of symmetry editing (docs/commands/subd_symmetry_edit.md) and SubDRelax
// (docs/commands/subd_stitch_relax.md): a status bar button showing the symmetry ("Sym X"), a click going on round
// Off, X, Y, Z; and SubDRelax's window, the viewports showing the result as its options change.
#include "MainWindow.h"

#include <QLabel>
#include <QStatusBar>
#include <QToolButton>

#include "Language.h"
#include "RelaxDialog.h"
#include "StatusBarFit.h"
#include "ViewportWidget.h"
#include "core/SubDMirrorEdit.h"

void MainWindow::installSymmetryHooks()
{
    m_symmetryButton = new QToolButton(statusBar());
    m_symmetryButton->setAutoRaise(true);
    m_symmetryButton->setObjectName(QStringLiteral("symmetryButton"));
    auto show = [this] {
        const dn::MirrorEditState& s = dn::mirrorEdit();
        m_symmetryButton->setText(!s.on()   ? qtr("Sym Off")
                                  : s.local ? qtr("Sym %1 Local", QString::fromLatin1(dn::mirrorAxisName(s.axis)))
                                            : qtr("Sym %1", QString::fromLatin1(dn::mirrorAxisName(s.axis))));
        m_symmetryButton->setToolTip(qtr("Symmetry editing: picked SubD parts take their partners across the mirror along. Click: Off, X, Y, Z (the Symmetry command sets World or Local)."));
        m_symmetryButton->setStyleSheet(s.on() ? QStringLiteral("QToolButton { color: white; background: #2f7de1; border: 1px solid #1f63bd; border-radius: 3px; padding: 1px 3px; margin: 0; }")
                                               : QString());
    };
    dn::mirrorEditChanged() = show;
    connect(m_symmetryButton, &QToolButton::clicked, this, [] {
        dn::MirrorEditState s = dn::mirrorEdit();
        s.axis = dn::MirrorAxis((int(s.axis) + 1) % 4);
        dn::setMirrorEdit(s);
    });
    show();
    // With the other toggles, after the gumball's rotation snap, not at the far right (the user, 2026-11-14: move it left);
    // the readout, which takes the room left over, stays after it.
    QStatusBar* sb = statusBar();
    if (m_readout) sb->removeWidget(m_readout);
    sb->addWidget(m_symmetryButton);
    if (m_readout) {
        sb->addWidget(m_readout, 1);
        m_readout->show();
    }

    m_runner.setRelaxAsker([this](const dn::RelaxOptions& start, std::function<void(const dn::RelaxOptions&)> changed) {
        return RelaxDialog::ask(this, start, [this, changed](const dn::RelaxOptions& o) {
            changed(o);
            const dn::Preview pv = m_runner.preview(ON_3dPoint::UnsetPoint);
            for (auto* v : m_viewports) v->setPreview(pv);
        });
    });
}
