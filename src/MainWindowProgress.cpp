// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The progress of long work (QuadRemesh, ShrinkWrap; docs/commands/remesh_ngons.md): a window with a bar and Cancel,
// shown once the work has taken half a second.
#include "MainWindow.h"

#include <algorithm>

#include <QCoreApplication>
#include <QProgressDialog>

bool MainWindow::showProgress(const std::string& what, double fraction)
{
    if (!m_progress) {
        m_progress = new QProgressDialog(this);
        m_progress->setWindowModality(Qt::WindowModal);
        m_progress->setMinimumDuration(500);
        m_progress->setRange(0, 1000);
        m_progress->setAutoReset(false);
        m_progress->setAutoClose(false);
        m_progress->setValue(0);
    }
    m_progress->setLabelText(QString::fromStdString(what) + QStringLiteral("…"));
    if (fraction >= 1) {
        m_progress->reset();
        m_progress->hide();
        m_progress->deleteLater();
        m_progress = nullptr;
        return true;
    }
    m_progress->setValue(int(std::clamp(fraction, 0.0, 1.0) * 999));
    QCoreApplication::processEvents();
    if (m_progress->wasCanceled()) {
        m_progress->hide();
        m_progress->deleteLater();
        m_progress = nullptr;
        return false;
    }
    return true;
}
